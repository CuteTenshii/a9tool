add_library(cheat SHARED
    dllmain.cpp
    hooks/d3d12_hook.cpp
    game/race.cpp
    game/racer_state.cpp
    game/build_guard.cpp
    game/connection.cpp
    features/online.cpp
    features/esp.cpp
    features/camera.cpp
    features/speedhack.cpp
    features/nitro.cpp
    features/invuln.cpp
    features/tokens.cpp
    features/menu.cpp
    features/config.cpp
    utils/log.cpp
    utils/unwind.cpp
    utils/memory.cpp
    utils/math.cpp
    utils/crash.cpp
)

target_include_directories(cheat PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Warnings on our own code only — vendor/ builds as separate targets and is not
# affected. -Wno-invalid-offsetof/-Wno-cast-function-type would just be noise
# here: reinterpreting game pointers is the whole point of this DLL.
target_compile_options(cheat PRIVATE -Wall -Wextra -Wno-unused-parameter)

target_link_libraries(cheat PRIVATE
    imgui
    minhook
    d3d12
    dxgi
    dxguid
    d3dcompiler
    psapi
    dwmapi
    dbghelp
)

# Statically embed all MinGW runtimes (libgcc, libstdc++, libwinpthread) so the
# injected DLL has no external MinGW dependencies. -static lets the linker use
# .a over .dll.a where available; Windows system DLLs (d3d12, dxgi, kernel32...)
# have no static counterpart in MinGW so they remain dynamic as intended.
target_link_options(cheat PRIVATE -static)

set_target_properties(cheat PROPERTIES
    OUTPUT_NAME "a9cheat"
    PREFIX ""
    SUFFIX ".dll"
)
