cmake_minimum_required(VERSION 3.20)
project(ai_native_daw CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "AI-Native DAW Fase 1: Windows 11 x64 (WASAPI).")
endif()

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
