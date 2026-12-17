# Evidencia Fase 2B.0 — línea base y auditoría

- **Fecha:** 2026-12-17
- **Rama:** `feature/qt6-migration` · **Commit base:** `dadaad8` (Fase 2A)
- **Alcance:** solo evidencia de línea base y auditoría; no se modificó código en esta subfase.
- **Informe:** `../PHASE_2B_AUDIT.md` · **Plan:** `../PHASE_2B_IMPLEMENTATION_PLAN.md` · **Guía:** `../LEARNING_GUIDE_PHASE_2B0.md`

## Logs (`logs/`)

| Archivo | Contenido |
|---|---|
| `baseline-commit.txt` | SHA del commit auditado (`dadaad8`) |
| `ctest-release.txt` | `ctest --test-dir build/qt-release -C Release --output-on-failure` — **8/8 passed**, 35,94 s |
| `ctest-debug.txt` | `ctest --test-dir build/qt-debug -C Debug --output-on-failure` — **8/8 passed**, 427,41 s |
| `core-tests-qt-release.{txt,json}` | `scripts/run_tests.py --exe build/qt-release/Release/daw_tests.exe --level full --jobs 4` — **516 ok, 0 fallos, 37/37 suites** |
| `core-tests-core-release.{txt,json}` | Igual sobre `build/core-release/Release/daw_tests.exe` (sin Qt) — **516 ok, 0 fallos, 37/37 suites** |
| `daw-info.json` | Salida de `build/qt-release/Release/daw.exe info` (164 herramientas, `formatVersion: 7`) |
| `build-qt-release.txt`, `build-core-release.txt`, `build-qt-debug.txt` | Cola (últimas 120 líneas) de la verificación incremental `cmake --build --preset ... --parallel 8` — exit 0 en los tres modos |

## Comandos reproducibles

```powershell
# CTest Qt (Release / Debug)
$env:PATH = "C:\Qt\6.12.1\msvc2022_64\bin;$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
ctest --test-dir build\qt-release -C Release --output-on-failure
ctest --test-dir build\qt-debug   -C Debug   --output-on-failure

# Suite del núcleo (Release Qt y core-only)
python scripts\run_tests.py --exe build\qt-release\Release\daw_tests.exe --level full --jobs 4 --report docs\qt6-migration\phase2b0\logs\core-tests-qt-release.json
python scripts\run_tests.py --exe build\core-release\Release\daw_tests.exe --level full --jobs 4 --report docs\qt6-migration\phase2b0\logs\core-tests-core-release.json

# Compilación incremental verificada
cmake --build --preset qt-release --parallel 8
cmake --build --preset qt-debug --parallel 8
cmake --build --preset core-release --parallel 8
```

## Notas honestas

- La CI de GitHub Actions (`.github/workflows/ci.yml`) **no se ejecutó en GitHub** desde este entorno; los pasos equivalentes se ejecutaron localmente.
- No se recompiló desde cero en 2B.0; los builds existentes de la línea base se verificaron con compilación incremental y las suites se ejecutaron sobre esos binarios. Un build limpio completo se repetirá en la primera subfase que modifique código (2B.1) y en 2B.10.
- Los avisos de fuentes/Qt en tests offscreen (`QFontDatabase: Cannot find font directory`, `Context2D ... Inter`) son ruido conocido del entorno y no afectan a los resultados.
- `docs/qt6-migration/phase2b0/logs/ctest-*.txt` y `core-tests-*.txt` se convirtieron de la salida UTF-16 de PowerShell a UTF-8 para lectura/diff limpios.
