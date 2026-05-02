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

foreach(sub minhook imgui)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/vendor/${sub}/CMakeLists.txt")
        message(FATAL_ERROR "vendor/${sub} missing — clone it first:\n"
            "  git clone --depth 1 https://github.com/TsudaKageyu/minhook vendor/minhook\n"
            "  git clone --depth 1 https://github.com/ocornut/imgui vendor/imgui_src && cp -a vendor/imgui_src/. vendor/imgui/ && rm -rf vendor/imgui_src")
    endif()
endforeach()

add_subdirectory(vendor/minhook)
add_subdirectory(vendor/imgui)
add_subdirectory(cheat)
add_subdirectory(injector)
add_subdirectory(testdll)
