cmake_minimum_required(VERSION 3.24)
project(CardboardRacingVR VERSION 0.2.0 LANGUAGES CXX)

if(NOT MSVC)
    message(FATAL_ERROR "Cardboard Racing VR (Windows) requiere MSVC")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# CRT estático: sin dependencia del redistribuible de Visual C++ (y recomendado para el futuro driver de SteamVR).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CRVR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# WIN32_LEAN_AND_MEAN evita el choque winsock.h / winsock2.h (ver 04-entorno-desarrollo.md).
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00)
add_compile_options(/utf-8 /permissive- /Zc:__cplusplus /MP)

function(crvr_warnings target)
    target_compile_options(${target} PRIVATE /W4 /we4715 /we4456 /we4457)
endfunction()

add_library(crvr_protocol INTERFACE)
target_include_directories(crvr_protocol INTERFACE "${CRVR_ROOT}/shared/protocols/cpp")

add_subdirectory(third_party)
add_subdirectory(common)
add_subdirectory(video-encoder)
add_subdirectory(tracking-server)
add_subdirectory(desktop-app)
add_subdirectory(steamvr-driver)
add_subdirectory(hand-tracking)

enable_testing()
add_subdirectory(tests)
