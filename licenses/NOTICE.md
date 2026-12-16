# Avisos de licencias de terceros — DAWAI Studio

Este directorio se despliega junto a `dawai-studio.exe` (carpeta `licenses/`) y
se muestra en la pantalla «Acerca de / Licencias» que se implementará en la
Fase 2/3.

## Qt 6.12.1 (LGPLv3, enlace dinámico)

DAWAI Studio usa **Qt 6.12.1** (MSVC 2022 x64) bajo los términos de la
**GNU Lesser General Public License v3 (LGPLv3)**, sin modificaciones en Qt.
La aplicación se enlaza dinámicamente contra las DLL oficiales de Qt, que se
distribuyen sin cambios en la carpeta de instalación para que el usuario pueda
sustituirlas o volver a enlazarlas.

- Texto LGPLv3: `licenses/LGPL-3.0.txt`
- Texto GPLv3 (referenciado por LGPLv3): `licenses/GPL-3.0.txt`
- Copyright: © The Qt Company Ltd. y los autores de Qt. «Qt» y los logotipos
  de Qt son marcas registradas de The Qt Company Ltd.
- Código fuente correspondiente de Qt 6.12.1:
  - <https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/>
  - <https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/>
- Módulos distribuidos con la aplicación (árbol de dependencias resuelto por
  `windeployqt`): Qt Core, Qt GUI, Qt Qml, Qt Quick, Qt Quick Controls 2,
  Qt Quick Dialogs 2, Qt Quick Layouts, Qt SVG, Qt Shader Tools y las
  dependencias de ejecución que arrastran (Qt Network, Qt OpenGL,
  Qt Quick Templates 2, plugins QML y de plataforma). Qt Test / QuickTest se
  usan solo en compilación y pruebas, no forman parte del producto desplegado.
- Avisos de terceros incluidos en Qt: documentados en el SBOM SPDX que
  acompaña a la distribución oficial de Qt 6.12.1
  (<https://doc.qt.io/qt-6/sbom.html>; en la instalación de desarrollo:
  `C:/Qt/6.12.1/msvc2022_64/sbom/`). Algunos componentes de terceros de los
  módulos enviados incluyen FreeType (FTL/GPLv2), HarfBuzz (MIT), libpng,
  zlib, PCRE2 (BSD), Yoga (MIT) y Double Conversion (BSD).

No se usan módulos de Qt con licencia exclusiva GPL/comercial (Qt Graphs,
Qt Quick 3D, Qt Quick Timeline, Qt Virtual Keyboard, Qt Qml Compiler, etc.).

## Activos de diseño previstos (Fase 2)

- **Inter** (tipografía) — SIL Open Font License 1.1; se incluirá `OFL.txt`
  junto con las fuentes en `src/ui/assets/fonts/`.
- **Lucide** (iconos SVG) — ISC License; el subconjunto derivado de Feather se
  rige además por MIT License; se incluirá `LICENSE` junto a los iconos en
  `src/ui/assets/icons/lucide/`.

## Componentes existentes del repositorio

- **VST3 SDK** (`third_party/vst3sdk`): Steinberg VST3 License (dual
  GPLv3/propietaria); se conserva su `LICENSE.txt` en el repositorio.
- **CLAP** (`third_party/clap`): MIT; se conserva su `LICENSE`.
