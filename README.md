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
«Desarrollo de escritorio con C++» (MSVC v143, Windows SDK, CMake).

```powershell
# Desde la raíz del repo, en una terminal de PowerShell:
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\daw.exe --help
.\build\Release\daw_tests.exe
```

O con el script (detecta VS vía vswhere y compila con MSVC directamente):

```powershell
.\scripts\build.ps1
.\build\daw_tests.exe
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

# GUI base (Win32): transporte, pistas, piano roll, guardar/cargar/render
.\build\daw-gui.exe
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
