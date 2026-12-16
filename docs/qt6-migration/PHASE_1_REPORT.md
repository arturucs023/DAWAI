# PHASE_1_REPORT — Integración de Qt 6.12.1 con CMake

- **Fecha:** 2026-12-16
- **Rama:** `feature/qt6-migration` (creada desde `main` en `0791cb1`; commit de Fase 0 `eab0b65`; commit independiente de Fase 1: el que incorpora este informe).
- **Alcance ejecutado:** únicamente Fase 1 + actualizaciones documentales solicitadas (Fase 2A en el plan, riesgos técnicos del puente y diseño futuro de IA). **No se ha iniciado la Fase 2.**
- **Regla preservada:** el núcleo (`src/core`, `src/audio`, `src/plugins`, `src/ai`, `src/json`, `src/main.cpp`), `src/gui_main.cpp`, `src/gui_studio_main.cpp`, `tests/tests.cpp` y `third_party/` **no se han modificado** (`git diff --name-only` sobre esas rutas = 0 archivos).

---

## 1. Resultado en una línea

CMake + `CMakePresets.json` compilan dos modos independientes: **core-only sin Qt** (CLI, GUI Win32 legacy, fixtures y tests) y **DAWAI Studio Qt 6.12.1** (`dawai-studio.exe` con módulo QML `Dawai.Studio`), con wrapper `scripts/build.ps1`, CI para ambos modos, despliegue `windeployqt` verificado desde carpeta limpia, licencias incluidas y **516/516 checks del núcleo** sobre binarios recién compilados + **3 pruebas Qt** en verde.

---

## 2. Dependencias instaladas y versiones reales

| Dependencia | Versión real verificada | Ubicación / evidencia |
|---|---|---|
| Qt (MSVC 2022 x64) | **6.12.1** | `C:/Qt/6.12.1/msvc2022_64`; `qmake6.exe -query QT_VERSION` → `6.12.1`; `Qt6Config.cmake` en `lib/cmake/Qt6` |
| Módulos Qt instalados | `qtbase`, `qtdeclarative`, `qtsvg`, `qttools`, `qtshadertools` | Repositorio oficial Qt 6.12.1; componentes CMake usados: Core, Gui, Qml, Quick, QuickControls2, QuickLayouts, QuickDialogs2, Svg, Test, QuickTest |
| CMake | **4.4.4** | `python -m pip install cmake==4.4.4` → persistente en `C:\Users\artur\AppData\Local\Programs\Python\Python312\Scripts\cmake.exe` (en PATH; ya no se usa la carpeta temporal de OpenCode) |
| MSVC | **19.44.35230** (VS 2022 17.14.45 Build Tools) | CMake lo localiza vía vswhere en la ruta existente de la máquina |
| Windows SDK | 10.0.26100 | Configure de CMake |
| Python | 3.12.10 | `python --version` |
| `scripts/install_qt.py` | Requiere Python 3.12 stdlib + 7-Zip o `py7zr` | Descarga oficial con verificación SHA-256 de `Updates.xml` y SHA-1 de cada `.7z` |
| `py7zr` | 1.1.4 | Dependencia instalada (fallback de extracción; en esta máquina se usó 7-Zip) |
| `aqtinstall` | 3.3.0 (instalado, **no pudo instalar Qt 6.12.1**) | `aqt list-qt windows desktop` lista 6.12.1, pero falla al pedir `qt6_6121/Updates.xml`: Qt 6.12 movió el repositorio a `qt6_6121/qt6_6121_msvc2022_64/Updates.xml`. El Qt Online Installer exige cuenta Qt (login forzado). |
| Licencia Qt | LGPLv3, enlace dinámico | Textos en `licenses/LGPL-3.0.txt`, `licenses/GPL-3.0.txt` y aviso `licenses/NOTICE.md`; se despliega carpeta `licenses/` |

**Instalación reproducible:** `python scripts/install_qt.py --outputdir C:/Qt`. El script es idempotente (si existe `Qt6Config.cmake` termina con código 0), descarga los 5 archivos oficiales (`qtbase`, `qtsvg`, `qtdeclarative`, `qttools`, `qtshadertools`), verifica sus hashes contra los `.sha1` oficiales y extrae en `C:/Qt/6.12.1/msvc2022_64`. El mismo script se usa en CI. Si Qt está explícitamente habilitado (`-DDAWAI_BUILD_QT_UI=ON` o preset `windows-qt-*`) y no se encuentra Qt ≥ 6.12.1 completo, el configure falla con un mensaje claro que incluye el comando de instalación; probado forzando `CMAKE_DISABLE_FIND_PACKAGE_Qt6=TRUE` (exit 1 con el mensaje esperado). `AUTO` sin Qt omite `dawai-studio` con aviso (exit 0).

---

## 3. Archivos modificados / creados y justificación

| Archivo | Cambio | Justificación |
|---|---|---|
| `CMakeLists.txt` | `cmake_minimum_required(3.25)`; `DAWAI_BUILD_QT_UI=AUTO|ON|OFF`; búsqueda de Qt (prefix, `QT_ROOT`, `CMAKE_PREFIX_PATH`, ruta estándar); target `dawai-studio` (`qt_add_executable` + `qt_add_qml_module` URI `Dawai.Studio`); instalación + `qt_generate_deploy_qml_app_script` con `windeployqt --no-translations --compiler-runtime --no-system-dxc-compiler`; licencias; tests Qt con CTest; targets de tests en consola. `dawlib`, `daw`, `daw-gui` (legacy), fixtures y `daw_tests` intactos. | Fase 1: integrar Qt 6 sin tocar el núcleo, permitir core-only sin Qt y error claro con `ON` sin Qt. |
| `CMakePresets.json` (nuevo) | Presets configure/build/test: `windows-core-release`, `windows-core-debug`, `windows-qt-release`, `windows-qt-debug` (y build/test `core-*`, `qt-*`). | Compilación unificada y reproducible por modo. |
| `scripts/build.ps1` | Reescrito como wrapper de CMake; conserva `-RunTests` y `-Full`; añade `-Mode auto|qt|core`, `-Config`, `-Preset`, `-Deploy`, `-Clean`; localiza CMake persistente; para `-Deploy` ejecuta el install con `vcvars64.bat` si hace falta (para que `windeployqt --compiler-runtime` copie `vc_redist.x64.exe`). | Unificar compilación; eliminar el build artesanal paralelo. |
| `scripts/install_qt.py` (nuevo) | Instalador reproducible desde el repositorio oficial de Qt con verificación de integridad. | aqtinstall 3.3.0 no soporta el layout 6.12 y el Online Installer exige cuenta; se usa el repositorio oficial sin intervención manual. |
| `scripts/run_tests.py` | Reglas de selección para `src/ui/`, `tests/qt/`, `tests/qml/` (módulo `qt-studio`, suelo smoke del núcleo), `licenses/`, `scripts/install_qt.py`; `CMakePresets.json` fuerza FULL. | Mantener el runner selectivo coherente con la nueva UI y build. |
| `.github/workflows/ci.yml` | Dos jobs: `core-only` (preset core-only, verificación de que no hay Qt en cache/targets, suite completa del núcleo, smoke `daw.exe info`) y `qt-studio` (cache + `scripts/install_qt.py`, preset Qt, build, suite del núcleo, CTest Qt, `cmake --install` con `windeployqt`, verificación desde carpeta limpia sin Qt en PATH). | CI para ambos modos de compilación. |
| `.gitignore` | Añade `CMakeUserPresets.json`. | Evitar presets locales versionados. |
| `src/ui/main.cpp` (nuevo) | Punto de entrada `dawai-studio.exe`: `QGuiApplication`, `QQuickStyle::Basic`, carga `Dawai.Studio/Main`, propiedades de versión runtime/compilación, flags `--version`, `--help`, `--smoke-test`, `--screenshot <png>`. | Andamiaje mínimo de Fase 1 sin controles ni funcionalidad simulada; flags de verificación/CI. |
| `src/ui/qml/Main.qml` (nuevo) | Ventana estática de identidad «Fase 1 · Integración Qt 6 + CMake» con versiones reales; sin controles de producto. | Evidencia visual y smoke de QML module; las vistas definitivas requieren Fase 2A/3. |
| `tests/qt/tst_studio_smoke.cpp` (nuevo) | Qt Test: versión de Qt enlazada = 6.12.1, carga `Main.qml` desde fuente sin warnings QML, comprueba `objectName`/`title`/`appName`. | Pruebas Qt nuevas. |
| `tests/qt/quicktest_main.cpp`, `tests/qml/tst_shell.qml` (nuevos) | Qt Quick Test: instancia `Main.qml` y verifica propiedades. | Pruebas QML nuevas. |
| `licenses/LGPL-3.0.txt`, `licenses/GPL-3.0.txt` (nuevos) | Textos oficiales GNU. | Cumplimiento LGPLv3. |
| `licenses/NOTICE.md` (nuevo) | Aviso de Qt 6.12.1 LGPLv3 dinámico, módulos, fuentes, terceros; Inter/Lucide previstos para Fase 2; terceros existentes. | Cumplimiento de licencias. |
| `docs/qt6-migration/MIGRATION_PLAN.md` | Añadida **Fase 2A — Visual Design & UX** (tres propuestas, identidad, prototipos de Arrangement/Piano Roll/Mixer/Channel Rack/AI Producer, distribución/workspaces, estados/diálogos/notificaciones, 1280×720/1920×1080/2560×1440, criterios de calidad visual, aprobación obligatoria antes de Fase 3); añadido **§2.9 Riesgos técnicos del puente Qt** (BlockingQueuedConnection, afinidad/ciclo de vida, cierre seguro, sincronización modelos/Scene Graph, vida de `WasapiEngine` y medidores, solicitudes obsoletas, coste de `publish`, permisos `allowDir`, compatibilidad de clientes); actualizado estado de Fase 1, riesgos y §12 de IA futura. | Modificaciones solicitadas. |
| `docs/qt6-migration/AI_INTEGRATION_FUTURE.md` (nuevo) | Documento de diseño futuro: proveedores externos API, modelos locales, selección de proveedor/modelo, tool calling sobre el dispatcher, contexto musical/proyecto, propuestas previas, dry-run/aprobación, undo, historial, permisos/costes y credenciales seguras; diferencia explícita del tutor actual basado en reglas. **No implementado.** | Solicitud §5. |
| `docs/qt6-migration/PHASE_1_REPORT.md` (este archivo) + `docs/qt6-migration/phase1/` | Informe, capturas reales, logs de pruebas y ejecución en carpeta limpia. | Entregables. |
| `README.md` | Arranque rápido actualizado a presets, instalación Qt, wrapper, despliegue y legacy. | Documentación coherente con el nuevo build. |

**No modificados:** todo el núcleo y motores, `tests/tests.cpp`, fixtures, GUI Win32 (`src/gui_studio_main.cpp`, `src/gui_main.cpp`), `third_party/`, `sdk/`, `examples/`.

---

## 4. Resultados de compilación

| Modo | Comando | Resultado |
|---|---|---|
| Core-only Release | `cmake --preset windows-core-release` + `cmake --build --preset core-release` | **OK** (configure + build limpios, 64,1 s). Target `dawai-studio.exe` **ausente**; `CMakeCache.txt` con `DAWAI_BUILD_QT_UI:STRING=OFF` y sin `Qt6_DIR`/`Qt6Core_DIR`. Binarios: `daw.exe`, `daw-gui.exe`, `daw_tests.exe`, `daw-test.clap`, `daw-test-vst.vst3` en `build/core-release/Release/`. |
| Qt Studio Release | `cmake --preset windows-qt-release` + `cmake --build --preset qt-release` | **OK** (build limpio 87,3 s; Qt 6.12.1 detectado en `C:/Qt/6.12.1/msvc2022_64/lib/cmake/Qt6`). Genera `build/qt-release/Release/dawai-studio.exe` + `tst_studio_smoke.exe`, `tst_qml_shell.exe` y todos los targets del núcleo. |
| Qt Studio Debug | `cmake --preset windows-qt-debug` + `cmake --build --preset qt-debug` | **OK** (80,6 s). `ctest --preset qt-debug -R "tst_|dawai_studio_smoke"` → **3/3 pasan** (1,41 s). |
| Core-only Debug | `cmake --preset windows-core-debug` + `cmake --build --preset core-debug` | **OK** (53,2 s). |
| Wrapper CMake | `.\scripts\build.ps1 -Mode core -RunTests` | **OK**: `ctest` ejecuta `daw_tests` (1/1, 23,6 s, exit 0). |
| Wrapper + deploy | `.\scripts\build.ps1 -Mode qt -Deploy` | **OK**: build + `windeployqt` en `build/qt-release/clean` (exit 0). |
| Error claro Qt ON sin Qt | configure con `-DDAWAI_BUILD_QT_UI=ON -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=TRUE` | Exit 1 con mensaje: «`DAWAI_BUILD_QT_UI=ON pero no se encontro Qt 6.12.1 completo (componentes: ...)`», ruta de instalación (`scripts/install_qt.py`) y alternativa core-only. |
| AUTO sin Qt | configure con `-DDAWAI_BUILD_QT_UI=AUTO -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=TRUE` | Exit 0; aviso «se omite dawai-studio (build core-only)». |
| GUI Win32 legacy | arranque de `build/core-release/Release/daw-gui.exe` | Proceso vivo con título `DAWAI Studio - AI-Native DAW` (2 s tras arranque); se cerró manualmente. |
| CLI | `build/core-release/Release/daw.exe --help` | Exit 0, ayuda correcta. |

---

## 5. Resultados de pruebas (sobre binarios recién compilados)

| Suite | Binario | Resultado | Log |
|---|---|---|---|
| Núcleo completo (37 suites) | `build/qt-release/Release/daw_tests.exe` | **516 ok, 0 fallos** (37/37 suites, 19,7 s) | `phase1/logs/core-suite-qt-release.txt` y `...report.json` |
| Núcleo completo (37 suites) | `build/core-release/Release/daw_tests.exe` | **516 ok, 0 fallos** (37/37 suites, 19,7 s) | `phase1/logs/core-suite-core-release.txt` y `...report.json` |
| Qt Test C++ (`tests/qt/tst_studio_smoke.cpp`) | `build/qt-release/Release/tst_studio_smoke.exe` (offscreen) | **4 passed, 0 failed** (2 funciones: versión Qt + carga QML sin warnings) | `phase1/logs/qt-test-cpp.txt` |
| Qt QuickTest (`tests/qml/tst_shell.qml`) | `build/qt-release/Release/tst_qml_shell.exe` (offscreen) | **3 passed, 0 failed** (1 función: instancia `Main.qml` y comprueba propiedades) | `phase1/logs/qt-test-qml.txt` |
| Smoke del ejecutable real | `dawai-studio.exe --smoke-test` (offscreen y carpeta limpia) | Exit 0: `SMOKE OK DAWAI Studio 0.1.0 (Qt 6.12.1, modulo QML Dawai.Studio cargado)` | `phase1/logs/clean-folder-run.txt` |
| CTest Qt (Release / Debug) | `ctest --test-dir build/qt-release -C Release -R "tst_|dawai_studio_smoke"` / `ctest --preset qt-debug ...` | **3/3** en ambos (0,32 s / 1,41 s) | salida en este informe |
| CI GitHub Actions | workflow actualizado | **Configurado, no ejecutado en GitHub desde este entorno**; sintaxis YAML validada y pasos equivalentes ejecutados localmente. | `.github/workflows/ci.yml` |

> `daw_tests` se ejecutó con `--report` en `build/` y las variables `DAWAI_LIBRARY_DB`/`DAWAI_LEARN_PROGRESS` redirigidas a `%TEMP%` para no dejar residuos en el repo. Los logs completos están en `docs/qt6-migration/phase1/logs/`.

**Aviso observado en tests offscreen:** `QFontDatabase: Cannot find font directory C:/Qt/6.12.1/msvc2022_64/lib/fonts` (Qt 6 ya no envía fuentes; en Windows real usa fuentes del sistema). No es fallo de test; la tipografía Inter propia se incorpora en Fase 2.

---

## 6. Capturas reales de la aplicación ejecutándose

| Archivo | Qué muestra | Cómo se obtuvo |
|---|---|---|
| `docs/qt6-migration/phase1/clean-folder-screenshot.png` (1120×700) | Ventana de `dawai-studio.exe` (Fase 1) renderizada desde la **carpeta limpia desplegada**, con Qt 6.12.1 en ejecución/compilación, versión 0.1.0 y módulo `Dawai.Studio 1.0`. | `build\qt-release\clean\bin\dawai-studio.exe --screenshot ...` con `PATH` reducido a `System32` y sin variables `QT_*`; `QQuickWindow::grabWindow()` de la ventana real. |
| `docs/qt6-migration/phase1/desktop-clean-run.png` (1136×739) | Ventana real en escritorio (marco incluido) del mismo ejecutable desplegado en carpeta limpia, proceso `dawai-studio.exe` con título `DAWAI Studio`, `IsWindowVisible=True`. | Lanzado con `Start-Process` desde `build\qt-release\clean\bin`, `PATH` reducido a `System32`, sin variables `QT_*`; captura del HWND de la ventana con `PrintWindow` (contenido completo, no recorte de pantalla). Proceso cerrado después. |

Ambas capturas son de la app real; el contenido es el andamiaje estático de Fase 1 (sin controles de producto ni funcionalidades simuladas).

---

## 7. Evidencia de despliegue en carpeta limpia

- **Origen:** `cmake --install build\qt-release --config Release --prefix build\qt-release\clean` ejecutado por el wrapper con entorno VS (`vcvars64.bat`) para que `windeployqt --compiler-runtime` copie el runtime.
- **Contenido:** `build\qt-release\clean\` → `bin\` (exe, `qt.conf`, DLLs Qt, `d3dcompiler_47.dll`, `vc_redist.x64.exe`), `plugins\`, `qml\`, `licenses\` (`LGPL-3.0.txt`, `GPL-3.0.txt`, `NOTICE.md`). Total **116 archivos, 92,9 MB**.
- **Verificación con `PATH=C:\WINDOWS\System32;C:\WINDOWS` y sin variables `QT_*`** (log `docs/qt6-migration/phase1/logs/clean-folder-run.txt`):
  - `dawai-studio.exe --version` → exit 0: `DAWAI Studio 0.1.0 (Qt 6.12.1, build Qt 6.12.1, MSVC 2022 x64)`
  - `dawai-studio.exe --smoke-test` → exit 0: `SMOKE OK DAWAI Studio 0.1.0 (Qt 6.12.1, modulo QML Dawai.Studio cargado)`
  - `dawai-studio.exe --screenshot ...` → exit 0: captura 1120×700 generada.
- **Runtime VC++:** `windeployqt` despliega `bin\vc_redist.x64.exe` (instalador oficial de Microsoft) en lugar de DLLs app-local; en esta máquina el runtime ya está presente y la ejecución con `PATH` recortado funcionó. En una máquina sin VC++ 2015-2022 x64 habría que ejecutar `vc_redist.x64.exe` (documentado como limitación).

---

## 8. Problemas encontrados y limitaciones pendientes

1. **`aqtinstall 3.3.0` no instala Qt 6.12.1:** el repositorio oficial cambió de layout (`qt6_6121/qt6_6121_msvc2022_64/...`); el error de aqt es `Failed to download checksum for ... Updates.xml`. El Qt Online Installer exige cuenta. Solución aplicada: `scripts/install_qt.py` contra el repositorio oficial con verificación SHA-256/SHA-1 (sin cuenta ni intervención manual). Si en el futuro aqt soporta el layout, el script sigue siendo válido y verificable.
2. **Dependencia del runtime VC++:** se despliega el instalador `vc_redist.x64.exe`, no DLLs app-local. La prueba de carpeta limpia se hizo en esta máquina (runtime presente); no se probó en una VM Windows limpia sin runtime. Alternativa futura: copiar CRT app-local o instalar silenciosamente en el instalador.
3. **Tamaño del despliegue (92,9 MB):** `windeployqt` incluye todos los estilos de Qt Quick Controls (Basic, Fusion, Imagine, Material, Universal, FluentWinUI3, Windows) y DLLs/plugin de `QtTest`/`QuickTest` pese a usar `QQuickStyle::Basic`. Optimización pendiente (Fase 8): excluir módulos/estilos no usados.
4. **Ventana de Fase 1 = andamiaje estático:** no hay vistas ni controles de producto; cualquier diseño visual definitivo queda supeditado a la **Fase 2A** (tres propuestas + aprobación) antes de la Fase 3. El texto usa la fuente del sistema (Segoe UI); Inter/Lucide se integran en Fase 2/2A.
5. **CI no ejecutada en GitHub Actions:** el workflow de dos jobs se actualizó y su YAML se validó localmente; los comandos equivalentes (instalación Qt, configure/build, tests, deploy, clean run) sí se ejecutaron en esta máquina. Queda pendiente ver la primera ejecución real en GitHub.
6. **Aviso de fuentes Qt en tests offscreen:** `QFontDatabase: Cannot find font directory .../lib/fonts` (Qt 6 no incluye fuentes); inocuo en Windows real y se resolverá al empaquetar Inter.
7. **Flags `--version`/`--smoke-test` en ejecutable GUI:** al ser subsistema Windows, PowerShell no muestra su salida si se invoca con `&`; funciona con `Start-Process -RedirectStandardOutput`/`cmd /c` y en CTest (documentado en el log).
8. **Rutas de build antiguas:** `build-cmake/` (cache antigua que apunta al CMake temporal de OpenCode) y binarios antiguos en `build/` siguen existiendo como artefactos ignorados; los nuevos builds usan `build/core-{release,debug}` y `build/qt-{release,debug}` con el CMake persistente. No se borraron para no destruir evidencia previa.
9. **Riesgos técnicos de Fases 2+** (revisados y documentados en `MIGRATION_PLAN.md` §2.9, sin implementar aún): interbloqueos de `BlockingQueuedConnection` en `PluginEditorBridge` (se prohíbe GUI→worker bloqueante y se usa petición con timeout), afinidad/ciclo de vida, cierre seguro con epochs, sincronización modelos GUI ↔ Scene Graph (snapshots inmutables por item), vida de `WasapiEngine`/medidores (worker + atómicos/ritmo acotado), acumulación de solicitudes obsoletas (coalescencia/debounce/epochs), coste de reconstrucción completa del renderer en cada mutación (commit al soltar, batches, jobs; mejora de núcleo diferida), permisos `allowDir` persistentes sin revocación en el núcleo (concesión mínima y auditoría; cambio aditivo futuro si se aprueba) y compatibilidad de clientes del dispatcher (paridad y suites de contrato).
10. **Integración real con LLM:** no implementada (solo documentada en `AI_INTEGRATION_FUTURE.md`). El tutor actual por reglas no es un LLM; la Fase 7 usará ese tutor y comandos reales.

---

## 9. Próximo paso

Detenerse aquí a la espera de aprobación. Tras ella, el orden acordado es **Fase 2** (puente C++/QML y componentes base sin vistas definitivas) y **Fase 2A — Visual Design & UX** (tres propuestas visuales diferenciadas, identidad propia, prototipos de Arrangement, Piano Roll, Mixer, Channel Rack y AI Producer, distribución/workspaces, estados/diálogos/notificaciones y adaptación a 1280×720, 1920×1080 y 2560×1440) antes de implementar las vistas definitivas en Fase 3.
