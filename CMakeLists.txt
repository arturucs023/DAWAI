cmake_minimum_required(VERSION 3.25)
project(ai_native_daw VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "AI-Native DAW Fase 1: Windows 11 x64 (WASAPI).")
endif()

# ---------------------------------------------------------------------------
# Nucleo C++20 (sin dependencias de Qt; identico en ambos modos de compilacion)
# ---------------------------------------------------------------------------
add_library(dawlib STATIC
    src/json/Json.cpp
    src/core/Project.cpp
    src/core/Commands.cpp
    src/audio/Wav.cpp
    src/audio/Render.cpp
    src/audio/Wasapi.cpp
    src/audio/Analysis.cpp
    src/audio/Effects.cpp
    src/audio/NativeInstruments.cpp
    src/audio/TimeStretch.cpp
    src/audio/AudioFile.cpp
    src/audio/Pdc.cpp
    src/audio/Loudness.cpp
    src/audio/Mp3.cpp
    src/audio/Recording.cpp
    src/ai/McpServer.cpp
    src/plugins/ClapHost.cpp
    src/plugins/Vst3Host.cpp
    third_party/vst3sdk/pluginterfaces/base/coreiids.cpp
    third_party/vst3sdk/pluginterfaces/base/funknown.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstinitiids.cpp
    third_party/vst3sdk/public.sdk/source/common/commoniids.cpp
)
target_include_directories(dawlib PUBLIC src third_party/clap/include)
target_include_directories(dawlib PRIVATE third_party/vst3sdk)
target_link_libraries(dawlib PUBLIC ole32 avrt uuid mfplat mfuuid ws2_32)

add_executable(daw src/main.cpp)
target_link_libraries(daw PRIVATE dawlib)

# GUI Win32 legacy (Studio owner-drawn). Se conserva hasta superar el gate de
# retirada definido en docs/qt6-migration/MIGRATION_PLAN.md.
add_executable(daw-gui WIN32 src/gui_studio_main.cpp)
target_link_libraries(daw-gui PRIVATE dawlib comdlg32)

set(VST3_SDK_SOURCES
    third_party/vst3sdk/public.sdk/source/vst/vstaudioeffect.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstbus.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstcomponent.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstcomponentbase.cpp
    third_party/vst3sdk/public.sdk/source/vst/vsteditcontroller.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstinitiids.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstnoteexpressiontypes.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstparameters.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstpresetfile.cpp
    third_party/vst3sdk/public.sdk/source/vst/vstrepresentation.cpp
    third_party/vst3sdk/public.sdk/source/common/commoniids.cpp
    third_party/vst3sdk/public.sdk/source/common/commonstringconvert.cpp
    third_party/vst3sdk/public.sdk/source/common/memorystream.cpp
    third_party/vst3sdk/public.sdk/source/common/openurl.cpp
    third_party/vst3sdk/public.sdk/source/common/pluginview.cpp
    third_party/vst3sdk/pluginterfaces/base/funknown.cpp
    third_party/vst3sdk/pluginterfaces/base/coreiids.cpp
    third_party/vst3sdk/pluginterfaces/base/ustring.cpp
    third_party/vst3sdk/pluginterfaces/base/conststringtable.cpp
    third_party/vst3sdk/public.sdk/source/common/readfile.cpp
    third_party/vst3sdk/public.sdk/source/common/systemclipboard_win32.cpp
    third_party/vst3sdk/public.sdk/source/common/threadchecker_win32.cpp
    third_party/vst3sdk/public.sdk/source/vst/utility/stringconvert.cpp
    third_party/vst3sdk/public.sdk/source/vst/utility/dataexchange.cpp
    third_party/vst3sdk/base/source/baseiids.cpp
    third_party/vst3sdk/base/source/fbuffer.cpp
    third_party/vst3sdk/base/source/fdebug.cpp
    third_party/vst3sdk/base/source/fdynlib.cpp
    third_party/vst3sdk/base/source/fobject.cpp
    third_party/vst3sdk/base/source/fstreamer.cpp
    third_party/vst3sdk/base/source/fstring.cpp
    third_party/vst3sdk/base/source/timer.cpp
    third_party/vst3sdk/base/source/updatehandler.cpp
    third_party/vst3sdk/base/thread/source/flock.cpp
    third_party/vst3sdk/base/thread/source/fcondition.cpp)
add_library(daw_test_vst3 SHARED tests/vst3_test_plugin.cpp ${VST3_SDK_SOURCES})
target_include_directories(daw_test_vst3 PRIVATE third_party/vst3sdk)
target_link_libraries(daw_test_vst3 PRIVATE shell32 ole32)
set_target_properties(daw_test_vst3 PROPERTIES OUTPUT_NAME "daw-test-vst" SUFFIX ".vst3")

add_library(daw_test_clap SHARED tests/clap_test_plugin.cpp)
target_include_directories(daw_test_clap PRIVATE third_party/clap/include)
set_target_properties(daw_test_clap PROPERTIES OUTPUT_NAME "daw-test" SUFFIX ".clap")

enable_testing()
add_executable(daw_tests tests/tests.cpp)
target_link_libraries(daw_tests PRIVATE dawlib)
add_test(NAME daw_tests COMMAND daw_tests)

# ---------------------------------------------------------------------------
# DAWAI Studio (Qt 6 + QML) - opcional segun DAWAI_BUILD_QT_UI
#   OFF  : core-only, no se busca Qt ni se enlaza ninguna biblioteca Qt.
#   ON   : Qt obligatorio; si falta, error claro con instrucciones.
#   AUTO : se compila si se encuentra Qt 6.12.1+; si no, se omite con aviso.
# ---------------------------------------------------------------------------
set(DAWAI_BUILD_QT_UI "AUTO" CACHE STRING "Construir DAWAI Studio con Qt 6 (ON | OFF | AUTO)")
set_property(CACHE DAWAI_BUILD_QT_UI PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${DAWAI_BUILD_QT_UI}" DAWAI_BUILD_QT_UI_MODE)
if(NOT DAWAI_BUILD_QT_UI_MODE MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "DAWAI_BUILD_QT_UI='${DAWAI_BUILD_QT_UI}' invalido. Valores: AUTO, ON, OFF.")
endif()

set(DAWAI_QT_MIN_VERSION "6.12.1")
set(DAWAI_QT_COMPONENTS Core Gui Qml Quick QuickControls2 QuickLayouts QuickDialogs2 Svg Test QuickTest)
set(DAWAI_QT_UI_ENABLED FALSE)

if(NOT DAWAI_BUILD_QT_UI_MODE STREQUAL "OFF")
    # Localizacion de Qt: -DCMAKE_PREFIX_PATH, variable de entorno QT_ROOT,
    # variable de entorno CMAKE_PREFIX_PATH (la usan CI/install-qt-action) o
    # ruta estandar de instalacion local C:/Qt/6.12.1/msvc2022_64.
    set(_dawai_qt_hints "")
    if(DEFINED ENV{QT_ROOT} AND NOT "$ENV{QT_ROOT}" STREQUAL "")
        list(APPEND _dawai_qt_hints "$ENV{QT_ROOT}")
    endif()
    if(DEFINED ENV{CMAKE_PREFIX_PATH} AND NOT "$ENV{CMAKE_PREFIX_PATH}" STREQUAL "")
        list(APPEND _dawai_qt_hints "$ENV{CMAKE_PREFIX_PATH}")
    endif()
    if(EXISTS "C:/Qt/6.12.1/msvc2022_64/lib/cmake/Qt6/Qt6Config.cmake")
        list(APPEND _dawai_qt_hints "C:/Qt/6.12.1/msvc2022_64")
    endif()
    if(_dawai_qt_hints)
        list(APPEND CMAKE_PREFIX_PATH ${_dawai_qt_hints})
        list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
    endif()

    find_package(Qt6 ${DAWAI_QT_MIN_VERSION} COMPONENTS ${DAWAI_QT_COMPONENTS} QUIET)

    if(Qt6_FOUND)
        set(DAWAI_QT_UI_ENABLED TRUE)
    elseif(DAWAI_BUILD_QT_UI_MODE STREQUAL "ON")
        string(REPLACE ";" ", " _comps "${DAWAI_QT_COMPONENTS}")
        message(FATAL_ERROR
            "DAWAI_BUILD_QT_UI=ON pero no se encontro Qt ${DAWAI_QT_MIN_VERSION} completo (componentes: ${_comps}).\n"
            "CMAKE_PREFIX_PATH actual: '${CMAKE_PREFIX_PATH}'\n"
            "Instale Qt 6.12.1 MSVC 2022 x64 (modulos qtbase, qtdeclarative, qtsvg, qtshadertools, qttools):\n"
            "  python scripts/install_qt.py --outputdir C:/Qt\n"
            "o pase -DCMAKE_PREFIX_PATH=<ruta a 6.12.1/msvc2022_64> / variable de entorno QT_ROOT.\n"
            "Para compilar solo el nucleo use el preset windows-core-release o -DDAWAI_BUILD_QT_UI=OFF.")
    else()
        message(STATUS "DAWAI_BUILD_QT_UI=AUTO: Qt ${DAWAI_QT_MIN_VERSION}+ no encontrado; se omite dawai-studio (build core-only).")
    endif()
endif()

if(DAWAI_QT_UI_ENABLED)
    message(STATUS "DAWAI Studio: Qt ${Qt6_VERSION} en ${Qt6_DIR}")
    qt_standard_project_setup(REQUIRES 6.12)

    set(DAWAI_STUDIO_VERSION "${PROJECT_VERSION}")
    qt_add_executable(dawai-studio WIN32
        src/ui/main.cpp
    )
    target_compile_definitions(dawai-studio PRIVATE
        DAWAI_STUDIO_VERSION="${DAWAI_STUDIO_VERSION}"
        DAWAI_QT_BUILD_VERSION="${Qt6_VERSION}"
    )
    set_source_files_properties(src/ui/qml/Main.qml PROPERTIES QT_RESOURCE_ALIAS "Main.qml")
    qt_add_qml_module(dawai-studio
        URI Dawai.Studio
        VERSION 1.0
        QML_FILES
            src/ui/qml/Main.qml
    )
    target_link_libraries(dawai-studio PRIVATE
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
    )

    include(GNUInstallDirs)
    install(TARGETS dawai-studio
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    if(COMMAND qt_generate_deploy_qml_app_script)
        qt_generate_deploy_qml_app_script(
            TARGET dawai-studio
            OUTPUT_SCRIPT _dawai_deploy_script
            NO_UNSUPPORTED_PLATFORM_ERROR
            DEPLOY_TOOL_OPTIONS --no-translations --compiler-runtime --no-system-dxc-compiler
        )
        install(SCRIPT ${_dawai_deploy_script})
    else()
        find_program(DAWAI_WINDEPLOYQT windeployqt HINTS "${Qt6_DIR}/../../../bin")
        if(DAWAI_WINDEPLOYQT)
            install(CODE "
                execute_process(COMMAND \"${DAWAI_WINDEPLOYQT}\" --release --qmldir \"${CMAKE_CURRENT_SOURCE_DIR}/src/ui/qml\" \"\${CMAKE_INSTALL_PREFIX}/dawai-studio.exe\")
            ")
        endif()
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/licenses")
        install(DIRECTORY licenses/ DESTINATION licenses)
    endif()

    # --- Pruebas Qt (solo cuando el preset Qt esta habilitado) ---
    qt_add_executable(tst_studio_smoke tests/qt/tst_studio_smoke.cpp)
    target_compile_definitions(tst_studio_smoke PRIVATE
        DAWAI_UI_QML_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/ui/qml"
        DAWAI_QT_EXPECTED_VERSION="${Qt6_VERSION}"
    )
    target_link_libraries(tst_studio_smoke PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
    add_test(NAME tst_studio_smoke COMMAND tst_studio_smoke)

    qt_add_executable(tst_qml_shell tests/qt/quicktest_main.cpp)
    target_compile_definitions(tst_qml_shell PRIVATE
        QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/qml"
    )
    target_link_libraries(tst_qml_shell PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::QuickTest)
    add_test(NAME tst_qml_shell COMMAND tst_qml_shell)

    # Los tests son aplicaciones de consola para que CTest capture la salida de Qt Test.
    set_target_properties(tst_studio_smoke tst_qml_shell PROPERTIES WIN32_EXECUTABLE FALSE)

    add_test(NAME dawai_studio_smoke COMMAND dawai-studio --smoke-test)

    foreach(_t tst_studio_smoke tst_qml_shell dawai_studio_smoke)
        set_tests_properties(${_t} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endforeach()
endif()
