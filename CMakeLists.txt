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
# JSON mínimo compartido (sin Qt ni dependencias externas). dawgraph lo usa sin
# enlazar dawlib, manteniendo independencia del motor legacy.
add_library(dawjson STATIC
    src/json/Json.cpp
)
target_include_directories(dawjson PUBLIC src)

add_library(dawlib STATIC
    src/core/Project.cpp
    src/core/FxGridModel.cpp
    src/core/RoutingGraphModel.cpp
    src/core/RoutingGraph.cpp
    src/core/Commands.cpp
    src/core/FxCommands.cpp
    src/audio/RoutingPlan.cpp
    src/audio/FxGridRuntime.cpp
    src/audio/FxPluginBridge.cpp
    src/core/session/PathGrants.cpp
    src/core/session/ProjectFileGuard.cpp
    src/core/session/ChangeSet.cpp
    src/core/session/SessionTypes.cpp
    src/core/session/IdempotencyCache.cpp
    src/core/session/EventJournal.cpp
    src/core/session/ProjectSession.cpp
    src/core/session/SessionManager.cpp
    src/ipc/Protocol.cpp
    src/ipc/Security.cpp
    src/ipc/NamedPipeTransport_Win32.cpp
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
target_link_libraries(dawlib PUBLIC dawjson dawgraph dawdsp ole32 avrt uuid mfplat mfuuid advapi32 bcrypt)

# Fase 2B.4: infraestructura DSP compartida mínima y motor modular dawgraph.
# C++20 puro, sin Qt y sin enlazar dawlib (solo dawjson/dawdsp).
add_library(dawdsp STATIC
    src/dsp/DspPrimitives.cpp
    src/dsp/EffectsDsp.cpp
)
target_include_directories(dawdsp PUBLIC src)

add_library(dawgraph STATIC
    src/graph/GraphTypes.cpp
    src/graph/NodeRegistry.cpp
    src/graph/BuiltinNodes.cpp
    src/graph/RoutingNodes.cpp
    src/graph/FxNodes.cpp
    src/graph/GraphValidation.cpp
    src/graph/GraphCompiler.cpp
    src/graph/GraphRuntime.cpp
    src/graph/GraphSerialization.cpp
    src/graph/GraphPublication.cpp
    src/graph/GraphApi.cpp
)
target_include_directories(dawgraph PUBLIC src)
target_link_libraries(dawgraph PUBLIC dawjson dawdsp)

add_executable(daw src/main.cpp)
target_link_libraries(daw PRIVATE dawclient dawlib)

# Fase 2B.1: cliente C++ reutilizable + daemon local headless + CLI de cliente.
add_library(dawclient STATIC
    src/client/CoreClient.cpp
    src/client/SessionEventStream.cpp
    src/client/ConnectedMcpServer.cpp
)
target_include_directories(dawclient PUBLIC src)
target_link_libraries(dawclient PUBLIC dawlib)

add_executable(dawai-core src/daemon/main.cpp)
target_link_libraries(dawai-core PRIVATE dawlib)

add_executable(dawai-client src/client/main.cpp)
target_link_libraries(dawai-client PRIVATE dawclient)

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

# Fase 2B.1: pruebas del daemon compartido, IPC, sesiones y RT base.
add_executable(tst_daemon tests/tst_daemon.cpp)
target_link_libraries(tst_daemon PRIVATE dawclient)
add_test(NAME tst_daemon COMMAND tst_daemon)

# Fase 2B.2: sincronizacion compartida (ChangeSets, eventos push, resync, resume).
add_executable(tst_sync tests/tst_sync.cpp)
target_link_libraries(tst_sync PRIVATE dawclient)
add_test(NAME tst_sync COMMAND tst_sync)

# Fase 2B.4: pruebas headless del motor modular dawgraph.
add_executable(tst_graph tests/tst_graph.cpp)
target_link_libraries(tst_graph PRIVATE dawgraph)
add_test(NAME tst_graph COMMAND tst_graph)

# Fase 2B.5: pruebas del RoutingGraph (API, audio, PDC, sidechain, v8, RT).
add_executable(tst_routing tests/tst_routing.cpp)
target_link_libraries(tst_routing PRIVATE dawlib)
add_test(NAME tst_routing COMMAND tst_routing)

# Fase 2B.5: prueba real WASAPI del routing (hot params, crossfade, niveles).
add_executable(tst_routing_live tests/tst_routing_live.cpp)
target_link_libraries(tst_routing_live PRIVATE dawlib)
add_test(NAME tst_routing_live COMMAND tst_routing_live)

# Fase 2B.6: pruebas del FX Grid (modelo, comandos, audio, PDC, presets, RT).
add_executable(tst_fxgrid tests/tst_fxgrid.cpp)
target_link_libraries(tst_fxgrid PRIVATE dawlib)
add_test(NAME tst_fxgrid COMMAND tst_fxgrid)

add_executable(dawgraph-demo src/graph/GraphDemoMain.cpp)
target_link_libraries(dawgraph-demo PRIVATE dawgraph dawlib)

# Benchmark manual C++ (sin Qt): render peak float vs PCM y BlockRenderer init.
add_executable(bench_2b2 tests/bench_2b2.cpp)
target_link_libraries(bench_2b2 PRIVATE dawlib)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    add_test(NAME tst_python_sdk
        COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_shared_session.py
                --exe-dir $<TARGET_FILE_DIR:dawai-core>)
    add_test(NAME tst_python_live_follow
        COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_live_follow_core.py
                --exe-dir $<TARGET_FILE_DIR:dawai-core>)
    add_test(NAME tst_python_routing
        COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_routing_sdk.py
                --exe-dir $<TARGET_FILE_DIR:dawai-core>)
    add_test(NAME tst_python_fxgrid
        COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_fxgrid_sdk.py
                --exe-dir $<TARGET_FILE_DIR:dawai-core>)
endif()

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
    set(DAWAI_UI_QML_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/qml")
    set(DAWAI_UI_QML_REL
        Main.qml
        FollowValidationSurface.qml
        RoutingGridSurface.qml
        FxGridSurface.qml
        components/GraphCanvas.qml
        theme/Theme.qml
        components/DButton.qml
        components/DIconButton.qml
        components/DTab.qml
        components/DPanel.qml
        components/DSectionHeader.qml
        components/DSplitView.qml
        components/DFader.qml
        components/DKnob.qml
        components/DMeter.qml
        components/DToast.qml
        components/DToastLayer.qml
        components/DSearchField.qml
        components/DDialog.qml
        components/DTooltip.qml
        components/DStatusBar.qml
        components/DEmptyState.qml
        dev/ComponentGallery.qml
    )
    set(DAWAI_UI_QML_ABS "")
    foreach(_rel IN LISTS DAWAI_UI_QML_REL)
        set(_abs "${DAWAI_UI_QML_ROOT}/${_rel}")
        get_filename_component(_base "${_rel}" NAME)
        set_source_files_properties("${_abs}" PROPERTIES QT_RESOURCE_ALIAS "${_base}")
        list(APPEND DAWAI_UI_QML_ABS "${_abs}")
    endforeach()
    set_source_files_properties("${DAWAI_UI_QML_ROOT}/theme/Theme.qml" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

    # Recursos del modulo: fuentes Inter (OFL 1.1), iconos Lucide (ISC) y licencias.
    file(GLOB _dawai_icons RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/assets/icons/lucide/*.svg")
    set(DAWAI_UI_ASSETS_REL
        assets/fonts/InterVariable.ttf
        assets/fonts/OFL.txt
        assets/icons/lucide/LICENSE
        ${_dawai_icons}
    )
    set(DAWAI_UI_ASSETS_ABS "")
    foreach(_rel IN LISTS DAWAI_UI_ASSETS_REL)
        set(_abs "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/${_rel}")
        set_source_files_properties("${_abs}" PROPERTIES QT_RESOURCE_ALIAS "${_rel}")
        list(APPEND DAWAI_UI_ASSETS_ABS "${_abs}")
    endforeach()

    # Libreria estatica con el puente, modelos, controladores, items Scene Graph
    # y el modulo QML Dawai.Studio (compartida por dawai-studio y los tests Qt).
    qt_add_library(dawai_studio_ui STATIC
        src/ui/bridge/BridgeTypes.cpp
        src/ui/bridge/CommandTransport.hpp
        src/ui/bridge/PermissionPolicy.cpp
        src/ui/bridge/PluginEditorTypes.cpp
        src/ui/bridge/ControlWorker.cpp
        src/ui/bridge/InProcessTransport.cpp
        src/ui/bridge/IpcTransport.cpp
        src/ui/bridge/DispatcherClient.cpp
        src/ui/app/PluginEditorBridge.cpp
        src/ui/app/StudioResources.cpp
        src/ui/app/WorkspaceState.cpp
        src/ui/app/MeterBridge.cpp
        src/ui/app/TransportController.cpp
        src/ui/app/ProjectController.cpp
        src/ui/app/SemanticNavigation.cpp
        src/ui/app/AgentActivityController.cpp
        src/ui/app/RoutingController.cpp
        src/ui/app/FxGridController.cpp
        src/ui/app/AppController.cpp
        src/ui/models/TrackListModel.cpp
        src/ui/models/ClipListModel.cpp
        src/ui/models/MidiNoteModel.cpp
        src/ui/models/AgentActivityModels.cpp
        src/ui/models/ToastModel.cpp
    )
    qt_add_qml_module(dawai_studio_ui
        URI Dawai.Studio
        VERSION 1.0
        OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Dawai/Studio"
        QML_FILES ${DAWAI_UI_QML_ABS}
        SOURCES
            src/ui/items/SvgIconItem.hpp
            src/ui/items/SvgIconItem.cpp
            src/ui/items/MidiPreviewItem.hpp
            src/ui/items/MidiPreviewItem.cpp
            src/ui/items/GraphCanvasItem.hpp
            src/ui/items/GraphCanvasItem.cpp
        RESOURCES ${DAWAI_UI_ASSETS_ABS}
    )
    set_target_properties(dawai_studio_ui PROPERTIES AUTOMOC ON AUTORCC ON)
    target_include_directories(dawai_studio_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    # El codigo generado de registro QML incluye las cabeceras de tipos por su nombre base.
    target_include_directories(dawai_studio_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/items" "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/app")
    target_link_libraries(dawai_studio_ui PUBLIC
        dawlib
        dawclient
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
    )

    qt_add_executable(dawai-studio WIN32
        src/ui/main.cpp
    )
    target_compile_definitions(dawai-studio PRIVATE
        DAWAI_STUDIO_VERSION="${DAWAI_STUDIO_VERSION}"
        DAWAI_QT_BUILD_VERSION="${Qt6_VERSION}"
    )
    target_link_libraries(dawai-studio PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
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

    # --- Pruebas Qt ---
    qt_add_executable(tst_studio_smoke tests/qt/tst_studio_smoke.cpp)
    target_compile_definitions(tst_studio_smoke PRIVATE
        DAWAI_QT_EXPECTED_VERSION="${Qt6_VERSION}"
    )
    target_link_libraries(tst_studio_smoke PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )

    qt_add_executable(tst_qml_shell tests/qt/quicktest_main.cpp)
    target_compile_definitions(tst_qml_shell PRIVATE
        QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/qml"
    )
    target_link_libraries(tst_qml_shell PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Test Qt6::QuickTest
    )

    qt_add_executable(tst_bridge tests/qt/tst_bridge.cpp)
    target_link_libraries(tst_bridge PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )

    qt_add_executable(tst_models tests/qt/tst_models.cpp)
    target_link_libraries(tst_models PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )

    qt_add_executable(tst_shared_session tests/qt/tst_shared_session.cpp)
    target_link_libraries(tst_shared_session PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    target_compile_definitions(tst_shared_session PRIVATE
        DAWAI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    qt_add_executable(tst_live_follow tests/qt/tst_live_follow.cpp)
    target_link_libraries(tst_live_follow PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    set_target_properties(tst_live_follow PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_live_follow COMMAND tst_live_follow)

    qt_add_executable(tst_live_follow_ui tests/qt/tst_live_follow_ui.cpp)
    target_link_libraries(tst_live_follow_ui PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    set_target_properties(tst_live_follow_ui PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_live_follow_ui COMMAND tst_live_follow_ui)

    qt_add_executable(tst_routing_ui tests/qt/tst_routing_ui.cpp)
    target_link_libraries(tst_routing_ui PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    set_target_properties(tst_routing_ui PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_routing_ui COMMAND tst_routing_ui)

    qt_add_executable(tst_fxgrid_ui tests/qt/tst_fxgrid_ui.cpp)
    target_link_libraries(tst_fxgrid_ui PRIVATE
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    set_target_properties(tst_fxgrid_ui PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_fxgrid_ui COMMAND tst_fxgrid_ui)

    if(Python3_FOUND)
        add_test(NAME tst_python_live_follow_studio
            COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_live_follow_studio.py
                    --exe-dir $<TARGET_FILE_DIR:dawai-studio>)
        set_tests_properties(tst_python_live_follow_studio PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()

    # Benchmark manual (no registrado en CTest): IPC Studio, MCP->GUI, resync, idle.
    qt_add_executable(bench_studio_shared tests/qt/bench_shared_session.cpp)
    target_link_libraries(bench_studio_shared PRIVATE
        dawai_studio_ui
        Qt6::Core psapi
    )
    set_target_properties(bench_studio_shared PROPERTIES WIN32_EXECUTABLE FALSE)

    # Benchmark manual Fase 2B.3: Live Agent Follow (50 pistas/300 clips/20k notas).
    qt_add_executable(bench_live_follow tests/qt/bench_live_follow.cpp)
    target_link_libraries(bench_live_follow PRIVATE
        dawai_studio_ui
        Qt6::Core Qt6::Gui psapi
    )
    set_target_properties(bench_live_follow PROPERTIES WIN32_EXECUTABLE FALSE)

    add_test(NAME tst_studio_smoke COMMAND tst_studio_smoke)
    add_test(NAME tst_qml_shell COMMAND tst_qml_shell)
    add_test(NAME tst_bridge COMMAND tst_bridge)
    add_test(NAME tst_models COMMAND tst_models)
    add_test(NAME tst_shared_session COMMAND tst_shared_session)
    add_test(NAME dawai_studio_smoke COMMAND dawai-studio --smoke-test)

    # Los tests son aplicaciones de consola para que CTest capture la salida de Qt Test.
    set_target_properties(tst_studio_smoke tst_qml_shell tst_bridge tst_models tst_shared_session tst_live_follow tst_live_follow_ui tst_routing_ui tst_fxgrid_ui PROPERTIES WIN32_EXECUTABLE FALSE)

    foreach(_t tst_studio_smoke tst_qml_shell tst_bridge tst_models tst_shared_session tst_live_follow tst_live_follow_ui tst_routing_ui tst_fxgrid_ui dawai_studio_smoke)
        set_tests_properties(${_t} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endforeach()

    # -----------------------------------------------------------------------
    # Fase 2A - DAWAI Design Preview (SOLO DESARROLLO, no se instala/despliega)
    # Entorno aislado de prototipado visual: datos DEMO + lectura del fixture
    # real de Fase 2. No enlaza el puente ni el Dispatcher y no es una vista
    # definitiva del producto.
    # -----------------------------------------------------------------------
    set(DAWAI_PREVIEW_QML_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src/design_preview/qml")
    set(DAWAI_PREVIEW_QML_REL
        ActivityPanel.qml
        AiProducerView.qml
        AiSummaryPanel.qml
        ArrangementView.qml
        AutomationMiniPanel.qml
        AutomationView.qml
        ChannelRackView.qml
        ClipEditorPanel.qml
        DeviceChainPanel.qml
        DeviceFaceDrums.qml
        DeviceFaceDynamics.qml
        DeviceFaceEQ.qml
        DeviceFaceSynth.qml
        DeviceFaceTime.qml
        DeviceRackView.qml
        EffectsPanel.qml
        HistoryPanel.qml
        InspectorPanel.qml
        InstrumentsPanel.qml
        JobsPanel.qml
        Main.qml
        MasteringPanel.qml
        MixerMiniPanel.qml
        MixerView.qml
        PBadge.qml
        PBrowserPanel.qml
        PButton.qml
        PContextMenu.qml
        PEmptyState.qml
        PFader.qml
        PIconButton.qml
        PKnob.qml
        PMeter.qml
        PNotePattern.qml
        PParamKnob.qml
        PProgress.qml
        PSearchField.qml
        PSegmented.qml
        PSelect.qml
        PSlider.qml
        PTheme.qml
        PToast.qml
        PToggle.qml
        PTopBar.qml
        PWaveform.qml
        PianoRollPanel.qml
        PianoRollView.qml
        RightPanel.qml
    )
    set(DAWAI_PREVIEW_QML_ABS "")
    foreach(_rel IN LISTS DAWAI_PREVIEW_QML_REL)
        set(_abs "${DAWAI_PREVIEW_QML_ROOT}/${_rel}")
        get_filename_component(_base "${_rel}" NAME)
        set_source_files_properties("${_abs}" PROPERTIES QT_RESOURCE_ALIAS "${_base}")
        list(APPEND DAWAI_PREVIEW_QML_ABS "${_abs}")
    endforeach()
    set_source_files_properties("${DAWAI_PREVIEW_QML_ROOT}/PTheme.qml" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

    qt_add_library(dawai_preview_ui STATIC
        src/design_preview/PreviewController.cpp
    )
    qt_add_qml_module(dawai_preview_ui
        URI Dawai.DesignPreview
        VERSION 1.0
        OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Dawai/DesignPreview"
        QML_FILES ${DAWAI_PREVIEW_QML_ABS}
    )
    set_target_properties(dawai_preview_ui PROPERTIES AUTOMOC ON)
    target_include_directories(dawai_preview_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_include_directories(dawai_preview_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/design_preview")
    target_compile_definitions(dawai_preview_ui PUBLIC
        DAWAI_PHASE2_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/phase2_demo.daw.json"
    )
    target_link_libraries(dawai_preview_ui PUBLIC
        dawlib
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
    )

    qt_add_executable(dawai-design-preview
        src/design_preview/main.cpp
    )
    target_compile_definitions(dawai-design-preview PRIVATE
        DAWAI_STUDIO_VERSION="${DAWAI_STUDIO_VERSION}"
    )
    target_link_libraries(dawai-design-preview PRIVATE
        dawai_preview_ui dawai_preview_uiplugin
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
    )

    # Pruebas Qt del prototipado Fase 2A (controlador fixture/DEMO + UI real)
    qt_add_executable(tst_design_preview_controller tests/qt/tst_design_preview_controller.cpp)
    target_link_libraries(tst_design_preview_controller PRIVATE
        dawai_preview_ui dawai_preview_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    )
    qt_add_executable(tst_design_preview_ui tests/qt/tst_design_preview_ui.cpp)
    target_link_libraries(tst_design_preview_ui PRIVATE
        dawai_preview_ui dawai_preview_uiplugin
        dawai_studio_ui dawai_studio_uiplugin
        Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Test
    )
    set_target_properties(tst_design_preview_controller tst_design_preview_ui PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_design_preview_controller COMMAND tst_design_preview_controller)
    add_test(NAME tst_design_preview_ui COMMAND tst_design_preview_ui)
    foreach(_t tst_design_preview_controller tst_design_preview_ui)
        set_tests_properties(${_t} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endforeach()
endif()
