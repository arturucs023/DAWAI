# PHASE_1_REPORT — Git, CI y saneamiento del repositorio

Fecha: 2026-12-12 · Alcance: solo infraestructura. Sin nuevas funciones,
sin cambios de formato ni de herramientas, sin borrados.

## 1. Estado inicial (inspección previa)

- Repositorio: **sin Git**, ~19 MB, 153 archivos (+2 generados al iniciar la fase).
- Artefactos detectados: 13 ficheros `.obj` en la raíz, `build/` con
  binarios/logs/capturas, descargas temporales. Código fuente y docs intactos.
- Herramientas: MSVC 14.44 (VS Build Tools 2022 en ruta no estándar,
  localizada vía vswhere), Windows SDK 10.0.26100. **CMake no instalado**
  en la máquina (instalación winget bloqueada en la sesión anterior).
- Baseline antes de tocar nada: binario existente `build/daw_tests.exe`
  → **170 ok, 0 fallos** (exit 0). SHA256 tests `DB04D42C…C0D6`, daw `FFEB477D…66F`.

## 2. Copia de seguridad verificable (antes de modificar)

- Destino nuevo (no existía, nada sobrescrito):
  `C:\Users\artur\Documents\projects\DAW-backup-fase1-20261212`
- Manifiesto SHA256: `…\DAW-backup-fase1-20261212.manifest.sha256`
- Verificación: manifiesto del original (155 archivos) == manifiesto de la
  copia, hash a hash. Script: `build/phase1_backup.py` (en backup).

## 3. Configuración Git

- `git init -b main` en la raíz. Sin remoto inicialmente; tras la
  designación del usuario, `origin = https://github.com/arturucs023/DAWAI`
  (repo remoto vacío, verificado con `ls-remote` sin referencias).
- `.gitignore`: directorios de build (`/build/*` con excepción de los dos
  scripts de verificación), `build-cmake/`, cachés de CMake, `*.obj/*.o/
  *.pdb/*.ilk/*.exp/*.exe/*.dll`, carpeta de VS e IDEs, `*.log`, temporales,
  `examples/out/` y cachés de Python. **No** se ignoran fuentes, docs (los
  12 documentos de diseño están incluidos), `third_party/clap` (MIT) ni configs.
- Commit inicial: `487f86e` «Estado inicial auditado» (117 archivos).
- Commit de CI: `80bd64d`. Este informe va en el tercer commit.

## 4. Archivos excluidos (permanecen en disco, ignorados por Git)

`.obj` de la raíz (13), `build/*` (binarios, capturas, logs, zips, wavs de
smoke), `build-cmake/*`, `examples/out/*` (salidas generadas de agentes).
**Ningún archivo original se ha borrado en esta fase**; todo sigue en la
copia de seguridad y en el árbol de trabajo, solo que fuera del control de versiones.

## 5. CI (`.github/workflows/ci.yml`)

GitHub Actions, `windows-latest`: checkout → mostrar herramientas →
CMake (VS 2022 x64) → build Release → `daw_tests.exe` → smoke `daw.exe info`
→ subida de logs si hay fallo. YAML validado localmente (parseo OK, 7 pasos).
**No hay jobs Linux/macOS: no se declara compatibilidad sin pruebas reales.**
Ejecución remota real (API de GitHub Actions, repo `arturucs023/DAWAI`):
run 49010108505 **falló** en el paso informativo (`cl` no está en PATH;
corregido en `c43de51`), run 49010300598 **falló** en la configuración
(generador «Visual Studio 17 2022» fijado a mano, inexistente en la imagen
actual del runner; corregido en `2856079` usando el generador por defecto),
run **49010617037: success** (todos los pasos, commit `2856079`).

## 6. Resultados de compilación (entorno limpio, sin artefactos previos)

CMake portable 4.4.4 en carpeta temporal externa (no instalado en el sistema):

| Ruta | Configuración | Resultado |
|---|---|---|
| CMake (directorio nuevo `build-cmake/`) | Release | ✅ compila; tests **170 ok, 0 fallos** |
| CMake (mismo árbol) | Debug | ✅ compila; tests **170 ok, 0 fallos** |
| `scripts/build.ps1` (MSVC directo) | Release-equivalente (/O2) | ✅ compila; tests **170 ok, 0 fallos** |

Compilador: MSVC 19.44.35230, estándar C++20 (`CMakeLists.txt`: 3.20+).

## 7. Resultados de pruebas (comparación con baseline)

- Baseline pre-cambios: 170/170. Post-cambios (3 rutas de build): **170/170 idéntico** — sin pérdida de funcionalidad ni de herramientas (78 registradas, conteo por `tools/list`).
- Subprocess `build/verify_subprocess.py`: **sin fallos** — MCP por stdio,
  API `serve` (render con peak real), CLI `render`, `info` (2 dispositivos).
- **WASAPI en dispositivo real**: `transport.play` ok y `playing:true`
  contra «Speaker (Realtek(R) Audio)» @ 48 kHz. Verificado por protocolo;
  la escucha subjetiva no es automatizable aquí.
- Formato de proyecto/render/stems: cubiertos por la misma suite (roundtrip
  v1→v2, WAV/stems), sin cambios en esta fase.

## 8. Problemas encontrados

1. CMake ausente en la máquina → resuelto con portable externo temporal;
   en CI el runner ya lo trae. **Pendiente de sistema:** no se instaló
   globalmente (sin cambios de sistema fuera del alcance).
2. `.obj` y artefactos en la raíz → ignorados por Git, no borrados.
3. Sin git hasta esta fase → riesgo ya mitigado con backup + commit inicial.
4. VS en ruta no estándar → CMake y `build.ps1` lo localizan vía vswhere ✔.

## 9. Limitaciones

- El CI remoto ya se ejecutó: verde en el run 49010617037 tras dos fallos
  de configuración corregidos (ver §5). Sin jobs Linux/macOS.
- La verificación WASAPI es de protocolo/dispositivo, no de escucha.
- El escaneo de plugins sigue siendo en proceso (riesgo preexistente, Fase 3).
- No se declara compatibilidad Linux/macOS.

## 10. Cambios realizados en esta fase

Nuevos: `.gitignore`, `.github/workflows/ci.yml`, este informe, repo Git
local + remoto `origin` configurado. Sin cambios funcionales, sin tocar
formato, dispatcher ni interfaz. Artefactos: ignorados, no eliminados.

## 11. Estado final del repositorio

- Commits: `487f86e` inicial → `80bd64d` CI → `525bde6` este informe →
  `c43de51` y `2856079` correcciones de CI tras los runs fallidos.
- Publicado en `origin` (`arturucs023/DAWAI`, rama `main`, que estaba vacío).
- Árbol limpio tras el commit; CI remoto en verde (run 49010617037).
- Copia de seguridad íntegra y verificable fuera del repo (ruta en §2).
- Fase 1 cerrada a la espera de autorización para la Fase 2.
