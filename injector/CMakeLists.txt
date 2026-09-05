add_executable(injector main.cpp)
set_target_properties(injector PROPERTIES OUTPUT_NAME "a9inject")

# wmain requires the Unicode entry point under MinGW.
# -static embeds MinGW runtimes (libstdc++, libgcc, libwinpthread) so the EXE
# runs without MSYS2/MinGW in PATH — same reason the cheat DLL does it.
if(MINGW)
    target_link_options(injector PRIVATE -municode -static)
endif()

# GetProcAddress returns FARPROC; every use here is a deliberate reinterpret_cast.
target_compile_options(injector PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type)
