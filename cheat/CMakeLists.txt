add_library(cheat SHARED
    dllmain.cpp
    hooks/d3d12_hook.cpp
    features/esp.cpp
    features/speedhack.cpp
    features/menu.cpp
    utils/memory.cpp
    utils/math.cpp
)

target_include_directories(cheat PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(cheat PRIVATE
    imgui
    minhook
    d3d12
    dxgi
    dxguid
    psapi
    dwmapi
    d3dcompiler
)

set_target_properties(cheat PROPERTIES
    OUTPUT_NAME "a9cheat"
    PREFIX ""
    SUFFIX ".dll"
)
