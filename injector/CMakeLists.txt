add_executable(injector
    main.cpp
    log.cpp
    manual_map.cpp
    process.cpp
    vtable_hints.cpp
)
set_target_properties(injector PROPERTIES OUTPUT_NAME "a9inject")

# wmain requires the Unicode entry point under MinGW; MSVC's linker infers
# wmainCRTStartup on its own. -static embeds the MinGW runtimes (libstdc++,
# libgcc, libwinpthread) so the EXE runs without MSYS2/MinGW in PATH — same
# reason the cheat DLL does it.
if(MINGW)
    target_link_options(injector PRIVATE -municode -static)
endif()

# GetProcAddress returns FARPROC; every use here is a deliberate reinterpret_cast
# that GCC would flag without -Wno-cast-function-type. MSVC does not warn on these.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(injector PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type)
endif()
