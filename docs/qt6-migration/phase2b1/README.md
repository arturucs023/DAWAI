# Evidencia Fase 2B.1 - Shared Core Daemon

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration` — **commit independiente de 2B.1** (base `45c8513`, Fase 2B.0)
- **Informe:** `../PHASE_2B1_REPORT.md` · **Arquitectura:** `../SHARED_CORE_ARCHITECTURE.md` · **Protocolo:** `../IPC_PROTOCOL.md` · **Seguridad:** `../SECURITY_CHANGES_2B1.md` · **Guía:** `../LEARNING_GUIDE_PHASE_2B1.md`
- **Nota:** validación local; **GitHub Actions no se ejecutó** desde este entorno.

## Logs (`logs/`)

| Archivo | Contenido | Resultado |
|---|---|---|
| `build-core-release.txt` | Cola de `cmake --build --preset core-release --parallel 8` | **OK**, exit 0, 15,20 s |
| `build-qt-release.txt` | Cola de `cmake --build --preset qt-release --parallel 8` | **OK**, exit 0, 170,74 s |
| `build-qt-debug.txt` | Cola de `cmake --build --preset qt-debug --parallel 8` | **OK**, exit 0, 161,65 s |
| `core-tests-core-release.{txt,json}` | `scripts/run_tests.py --exe build/core-release/Release/daw_tests.exe --level full --jobs 4` | **516 ok / 0 fallos / 37/37 suites**, wall 22,7 s |
| `core-tests-qt-release.{txt,json}` | Igual sobre `build/qt-release/Release/daw_tests.exe` | **516 ok / 0 fallos / 37/37 suites**, wall 21,3 s |
| `tst-daemon-release.txt` | `build/core-release/Release/tst_daemon.exe` (unit + standalone + flujo real + concurrencia + crash + audio real) | **251 ok / 0 fallos**, exit 0, 8,13 s; audio real peak 0,194869 |
| `tst-daemon-debug.txt` | `build/qt-debug/Debug/tst_daemon.exe` | **251 ok / 0 fallos**, exit 0, 113,16 s |
| `ctest-release.txt` | `ctest --preset qt-release` | **9/9 passed**, 43,60 s |
| `ctest-debug.txt` | `ctest --preset qt-debug` | **9/9 passed**, 536,16 s |
| `daw-info.json` | `build/qt-release/Release/daw.exe info` (164 herramientas, v7) | **164 tools, `formatVersion: 7`**, 3 salidas |
| `dawai-core-dependents.txt` | `dumpbin /dependents build/qt-release/Release/dawai-core.exe` (sin DLLs Qt) | **Sin DLLs Qt** (solo sistema/CRT) |
| `gui-win32-smoke.txt` | Arranque/cierre controlado de `daw-gui.exe` Win32 | **OK**: ventana visible + cierre WM_CLOSE limpio, exit 0 |
| `daw-render-standalone.txt` | `daw.exe render tests/fixtures/phase2_demo.daw.json <temp>/demo-render.wav` | **OK**: 180000 frames, 3,75 s, peak 1,4721776 |
| `dawai-core-version.txt`, `dawai-client-help.txt` | Versión/ayuda CLI | **OK**: `0.1.0-2b1 (C++20, sin Qt)` |

`daw.exe serve` standalone se prueba con proceso real dentro de `tst_daemon` (resultado incluido en `tst-daemon-release.txt` y `tst-daemon-debug.txt`; 5 checks de permisos/actor/confirm).

## Comandos reproducibles

```powershell
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"

# Compilaciones finales (incrementales; ejecutar en serie, no en paralelo)
cmake --preset windows-core-release
cmake --build --preset core-release --parallel 8
cmake --preset windows-qt-release
cmake --build --preset qt-release --parallel 8
cmake --preset windows-qt-debug
cmake --build --preset qt-debug --parallel 8

# Núcleo Release (Qt y core-only) con informe JSON
python scripts\run_tests.py --exe build\core-release\Release\daw_tests.exe --level full --jobs 4 --report docs\qt6-migration\phase2b1\logs\core-tests-core-release.json
python scripts\run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 4 --report docs\qt6-migration\phase2b1\logs\core-tests-qt-release.json

# Daemon/IPC/RT (Release y Debug)
.\build\core-release\Release\tst_daemon.exe
.\build\qt-debug\Debug\tst_daemon.exe

# CTest completo (Release y Debug)
$env:QT_QPA_PLATFORM = "offscreen"
ctest --preset qt-release
ctest --preset qt-debug

# Info 164 comandos y dependencias sin Qt
.\build\qt-release\Release\daw.exe info | Out-File -Encoding utf8 docs\qt6-migration\phase2b1\logs\daw-info.json
& 'C:\Users\artur\Documents\projects\roblox\rbx-executor\tools\vs\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\dumpbin.exe' /dependents build\qt-release\Release\dawai-core.exe | Out-File -Encoding utf8 docs\qt6-migration\phase2b1\logs\dawai-core-dependents.txt
```

## Cobertura funcional obligatoria (resumen)

El flujo obligatorio se ejecuta en `tst_daemon` con proceso `dawai-core.exe` real, `CoreClient` C++ real y un proceso cliente B independiente (`tst_daemon.exe --helper-b`): crear sesión vacía, conectar A, crear pista MIDI, conectar B independiente, B observa pista y crea clip, A consulta proyecto, ambos añaden notas y convergen, batch válido (un undo/revisión/publicación), batch inválido con rollback y `failedIndex`, `expectedRevision` obsoleta, reintento `opId` y conflicto/aislamiento, cliente restricted e intentos de elevación (permisos/actor/confirm), desconexión de ambos y reconexión con persistencia, grant-path/save/render WAV con peak, revocación de grant, lock entre sesiones, modificación externa, cierre con job activo y apagado ordenado del daemon con log sin tokens. Ver `../PHASE_2B1_REPORT.md` §5.

## Notas honestas

- Los logs de PowerShell se convierten a UTF-8 para lectura/diff limpios (Windows PowerShell 5 usa UTF-16 en `Out-File`/redirecciones).
- La disponibilidad de dispositivo de audio real depende de la máquina: en este entorno se detectó `Altavoces (Artur)` 48 kHz estéreo y la prueba real de salida verificó `peak > 0`; la suite previa también ejecutó grabación real (si no hay dispositivo, los tests lo registran como SKIP y no fallan).
- No se ejecutaron sanitizers ASan/TSan (no configurados en los presets); sí se ejecutó Debug con asserts/checks de STL de MSVC, que detectaron y permitieron corregir dos órdenes de memoria atómicos inválidos. `Application Verifier` está instalado pero no se habilitó globalmente.
- `daw-gui.exe` es la GUI Win32 legacy; el smoke solo verifica arranque/cierre controlado en este entorno, no interacción manual completa.
- El formato de proyecto sigue en v7; no se implementó v8 ni 2B.2+.
