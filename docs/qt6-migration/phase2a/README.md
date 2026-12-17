# Evidencias de Fase 2A — `docs/qt6-migration/phase2a/`

Capturas reales del prototipo `dawai-design-preview` (Qt 6.12.1 / QML), generadas desde el ejecutable real con `scripts/capture_phase2a.py` en plataforma `offscreen` (render real de Qt Quick, DPR=1, sin ventanas robando foco) y datos DEMO + lectura del fixture versionado `tests/fixtures/phase2_demo.daw.json`. **No son vistas definitivas del producto.**

- **Fecha:** 2026-12-17
- **Ejecutable:** `build/qt-release/Release/dawai-design-preview.exe` (Release)
- **Manifiesto:** `captures/manifest.json` — 73 capturas, 0 fallos, tamaño por archivo y SHA-256; también indica variante/vista/workspace/tamaño/escala.
- **Cómo regenerar:** `python scripts/capture_phase2a.py` (ver `--help` para filtros `--only`, `--variants`, `--views`, `--resolutions`, `--dry-run`).
- **Regenerar solo una vista/variante:** `python scripts/capture_phase2a.py --only views --variants A1 --views arrangement --resolutions 1280x720`

## Estructura

### `captures/<A1|A2|A3>/<vista>/<resolución>.png` — 54 capturas

- **Variantes (3):** `A1` Modular Dark, `A2` Modular Creative, `A3` Modular Minimal.
- **Vistas principales (6):** `arrangement`, `pianoRoll`, `rack`, `mixer`, `devices`, `ai`.
- **Resoluciones (3):** `1280x720.png`, `1920x1080.png`, `2560x1440.png`.
- Cada vista usa el workspace por defecto asociado en CLI: Arrangement → Production; Piano Roll → Composition; Channel Rack → Composition (con panel inferior Piano Roll); Mixer → Mixing; Device Rack → Sound Design; AI Producer → AI Production.
- Ejemplo: `captures/A1/arrangement/1280x720.png`, `captures/A2/devices/1920x1080.png`, `captures/A3/ai/2560x1440.png`.

### `dpi/<vista>-<variante>/scale-<pct>.png` — 6 capturas

- `dpi/arrangement-A1/scale-100.png` (1280×720, logical 1280×720)
- `dpi/arrangement-A1/scale-125.png` (1600×900)
- `dpi/arrangement-A1/scale-150.png` (1920×1080)
- `dpi/arrangement-A1/scale-200.png` (2560×1440)
- `dpi/devices-A1/scale-150.png` (1920×1080)
- `dpi/ai-A1/scale-200.png` (2560×1440)

Todas usan la misma ventana lógica 1280×720 con `--scale` aplicado antes de crear QGuiApplication (`QT_SCALE_FACTOR`); se valida que fuentes, iconos, controles y Canvas escalan sin recortes.

### `states/<nombre>.png` — 13 capturas (1280×720, A1 salvo indicación)

- `mastering-workspace-A1-1280x720.png` — workspace Mastering: Device Rack en modo Master (EQ maestro/compresor multibanda/limitador) + automatización compacta + panel masterización.
- `mastering-workspace-A2-1280x720.png`, `mastering-workspace-A3-1280x720.png` — el mismo workspace en A2/A3.
- `right-jobs-A1-1280x720.png` — panel derecho Trabajos (en curso cancelable, en cola, completado, error de ejemplo).
- `right-history-A1-1280x720.png` — panel derecho Historial.
- `right-activity-A1-1280x720.png` — panel derecho Actividad de agentes (filtros y log de ejemplo).
- `right-mastering-A1-1280x720.png` — panel derecho Masterización.
- `right-ai-summary-A1-1280x720.png` — panel derecho AI Producer resumen.
- `bottom-effects-A1-1280x720.png` — panel inferior Efectos.
- `bottom-mixer-A1-1280x720.png` — panel inferior Mixer compacto.
- `bottom-devices-A1-1280x720.png` — panel inferior cadena de dispositivos.
- `bottom-automation-A1-1280x720.png` — panel inferior Automatización compacta.
- `ai-with-activity-right-A1-1280x720.png` — workspace AI Production con panel derecho de actividad visible.

### `logs/`

- `ctest-release.txt` — CTest Release completo (8/8).
- `ctest-debug.txt` — CTest Debug completo.
- `tst_design_preview_controller.txt`, `tst_design_preview_ui.txt` — salida de los tests Qt de prototipado (el de UI omite las líneas `QWARN` repetitivas de fuentes en entorno offscreen, mismo aviso conocido de Fase 2; incluye PASS/Totals).
- `core-tests-qt-release.{txt,json}`, `core-tests-core-release.{txt,json}` — suite completa del núcleo (516 checks, 37 suites) sobre binarios frescos Qt Release y core-only.
- `capture-phase2a.txt` — log de generación de las 73 capturas.

## Revisión crítica y notas

- Las capturas se revisaron visualmente; se corrigieron durante la fase: textos de 8 px (suelo 9 px), contraste de `text3`, desbordes en paneles derechos estrechos, centrado/relleno de faceplates y Device Rack en pantallas altas, monitor de señal + macros en Device Rack, escalado responsivo de AI Producer, nombres de audio DEMO, tiles del panel de dispositivos y estado de foco/ayuda.
- La evidencia válida es la descrita en este README y en `captures/manifest.json`; las capturas preliminares de mitad de sesión no se incluyen en la entrega final.
- La barra de desarrollo superior (`PROTOTIPO 2A`) aparece en las capturas porque forma parte del entorno de prototipado; es solo de desarrollo y no se despliega con el producto.
