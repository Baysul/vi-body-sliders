cmake_minimum_required(VERSION 3.24)
project(LuciaShape LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(shape_core STATIC plugin/src/shape_core.cpp plugin/src/play_as.cpp)

include(CTest)
if(BUILD_TESTING)
    add_executable(test_core plugin/tests/test_core.cpp)
    target_link_libraries(test_core PRIVATE shape_core)
    add_test(NAME presets_and_switching COMMAND test_core
        "${CMAKE_CURRENT_SOURCE_DIR}/presets/presets.ini"
        "${CMAKE_CURRENT_SOURCE_DIR}/plugin/tests/vectors.txt")
endif()

if(WIN32)
    if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "Use the x64 MSVC ABI with clang-cl or MSVC.")
    endif()
    add_library(lucia-shape MODULE plugin/src/plugin.cpp plugin/src/game.cpp)
    target_link_libraries(lucia-shape PRIVATE shape_core)
    target_include_directories(lucia-shape PRIVATE plugin/third_party/vise)
    target_compile_definitions(lucia-shape PRIVATE UNICODE _UNICODE)
    # Guarded game calls need asynchronous exception handling.
    target_compile_options(lucia-shape PRIVATE /EHa /utf-8)
    set_target_properties(lucia-shape PROPERTIES PREFIX "" SUFFIX ".asi")
endif()
