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
    src/audio/Pdc.cpp
    src/audio/Loudness.cpp
    src/audio/Mp3.cpp
    src/audio/Recording.cpp
    src/ai/McpServer.cpp
    src/plugins/ClapHost.cpp
)
target_include_directories(dawlib PUBLIC src third_party/clap/include)
target_link_libraries(dawlib PUBLIC ole32 avrt uuid mfplat mfuuid)

add_executable(daw src/main.cpp)
target_link_libraries(daw PRIVATE dawlib)

add_executable(daw-gui WIN32 src/gui_main.cpp)
target_link_libraries(daw-gui PRIVATE dawlib comdlg32)

add_library(daw_test_clap SHARED tests/clap_test_plugin.cpp)
target_include_directories(daw_test_clap PRIVATE third_party/clap/include)
set_target_properties(daw_test_clap PROPERTIES OUTPUT_NAME "daw-test" SUFFIX ".clap")

enable_testing()
add_executable(daw_tests tests/tests.cpp)
target_link_libraries(daw_tests PRIVATE dawlib)
add_test(NAME daw_tests COMMAND daw_tests)
