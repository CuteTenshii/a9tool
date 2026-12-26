cmake_minimum_required(VERSION 3.20)

# Auto-apply the MinGW-w64 cross-compilation toolchain when building on Linux.
# Must be set before the first project() call so CMake uses it for compiler detection.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/mingw-w64.cmake"
        CACHE FILEPATH "" FORCE)
    message(STATUS "Linux host: auto-applying MinGW-w64 toolchain")
endif()

project(a9tool LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# MSVC: embed the CRT statically (always /MT, both configs). The injected DLL
# must have no runtime DLL dependencies - the same reason the MinGW build uses
# -static.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/vendor/minhook/CMakeLists.txt")
    message(FATAL_ERROR "vendor/minhook missing — init submodules first:\n"
        "  git submodule update --init")
endif()
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/vendor/imgui/imgui.cpp")
    message(FATAL_ERROR "vendor/imgui missing — init submodules first:\n"
        "  git submodule update --init")
endif()

add_subdirectory(vendor/minhook)

# Dear ImGui ships no top-level CMake build, so the target is defined here and
# a pristine submodule checkout builds without untracked files inside it.
add_library(imgui STATIC
    vendor/imgui/imgui.cpp
    vendor/imgui/imgui_draw.cpp
    vendor/imgui/imgui_tables.cpp
    vendor/imgui/imgui_widgets.cpp
    vendor/imgui/backends/imgui_impl_win32.cpp
    vendor/imgui/backends/imgui_impl_dx12.cpp
)
target_include_directories(imgui PUBLIC
    ${CMAKE_SOURCE_DIR}/vendor/imgui
    ${CMAKE_SOURCE_DIR}/vendor/imgui/backends
)
target_link_libraries(imgui PUBLIC d3d12 dxgi)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

add_subdirectory(cheat)
add_subdirectory(injector)
