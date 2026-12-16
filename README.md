# AI-NATIVE DAW

DAW profesional en C++ nativo (Windows 11 x64) cuyo núcleo está diseñado para
control completo por agentes de IA mediante API estructurada y MCP, con la
misma superficie de operaciones que la interfaz gráfica (paridad interfaz/API).

> Estado: **fases 0–9 abordadas con verificación por fase** (170 checks,
> MCP/serve/render por subprocess, WASAPI en dispositivo real, host CLAP
> end-to-end con fixture, GUI capturada en pantalla, agentes de ejemplo).
> Lo implementado, lo parcial y lo pendiente —sin maquillar— en
> `docs/05-roadmap-status.md` e evidencias en `docs/VALIDATION.md`.

## Arranque rápido (Windows)

Requisitos: Visual Studio 2022 Build Tools con carga de trabajo
«Desarrollo de escritorio con C++» (MSVC v143, Windows SDK), CMake >= 3.25
(`python -m pip install cmake==4.4.4`) y, solo para la interfaz Qt Studio,
Qt 6.12.1 MSVC 2022 x64 (ver `docs/qt6-migration/`).

La compilación está unificada en CMake + `CMakePresets.json`:

```powershell
# Core-only (sin Qt): CLI, GUI Win32 legacy, fixtures y tests
cmake --preset windows-core-release
cmake --build --preset core-release
ctest --preset core-release
.\build\core-release\Release\daw.exe --help

# DAWAI Studio (Qt 6.12.1 + QML). Si Qt no esta, configure falla con mensaje claro.
python .\scripts\install_qt.py --outputdir C:\Qt   # instalacion reproducible (repo oficial + SHA)
cmake --preset windows-qt-release
cmake --build --preset qt-release
ctest --preset qt-release -R "tst_|dawai_studio_smoke"

# Despliegue con windeployqt en carpeta limpia
cmake --install build\qt-release --config Release --prefix build\qt-release\clean
.\build\qt-release\clean\bin\dawai-studio.exe --version
```

Wrapper compatible con CMake (sustituye al build artesanal; conserva `-RunTests` y `-Full`):

```powershell
.\scripts\build.ps1                      # auto: Qt si esta instalado; si no, core-only
.\scripts\build.ps1 -Mode core -RunTests
.\scripts\build.ps1 -Mode qt -RunTests
.\scripts\build.ps1 -Mode qt -Deploy     # build + windeployqt en build\qt-release\clean
```

Documentación de la migración Qt: `docs/qt6-migration/` (auditoría, plan, riesgos,
informe de Fase 1 y diseño futuro de IA).

```powershell
python .\examples\agents.py   # agentes especializados end-to-end
```

## Modos de ejecución

```powershell
# Servidor MCP por stdio (para agentes IA compatibles con MCP)
.\build\Release\daw.exe mcp

# API local: comandos JSON por línea (stdin) -> respuesta JSON por línea (stdout)
# También arranca WASAPI si hay dispositivo de salida.
.\build\Release\daw.exe serve

# Render offline de un proyecto a WAV (sin GUI, sin dispositivo)
.\build\Release\daw.exe render proyecto.daw.json salida.wav

# Info del sistema / capacidades
.\build\daw.exe info

# GUI Win32 legacy (se conserva hasta superar el gate de retirada)
.\build\core-release\Release\daw-gui.exe

# Nueva interfaz Qt 6 / QML (Fase 1: andamiaje; vistas definitivas tras Fase 2A)
.\build\qt-release\Release\dawai-studio.exe
```

Formato de comandos (API local y ejemplo para `tools/call` de MCP):

```json
{"id":1,"command":"track.create","params":{"kind":"midi","name":"Bajo"},"permissions":["read","edit"]}
{"id":2,"command":"midi.add_note","params":{"trackId":1,"clipId":2,"pitch":45,"startTick":0,"lengthTicks":240,"velocity":100}}
```

## Estructura

| Ruta | Contenido |
|---|---|
| `docs/` | Fase 0: arquitectura, contratos, formato de proyecto, plan de pruebas |
| `src/json/` | DOM JSON mínimo sin dependencias (parseo/serialización) |
| `src/core/` | Project Engine, modelo, validación, historial, dispatch de comandos |
| `src/audio/` | Transporte, sintetizador interno, render offline, WAV, WASAPI |
| `src/ai/` | Servidor MCP (stdio) y registro de herramientas |
| `src/main.cpp` | CLI: `mcp`, `serve`, `render`, `info` |
| `tests/` | Pruebas unitarias, de integración y de aceptación |

## Documentación

- `docs/01-architecture.md` — subsistemas, hilos y reglas de tiempo real
- `docs/02-contracts.md` — API/MCP, permisos, errores, transacciones
- `docs/03-project-format.md` — formato `.daw.json` versionado
- `docs/04-test-plan.md` — criterios de aceptación y pruebas
- `docs/05-roadmap-status.md` — estado por fases y limitaciones conocidas
