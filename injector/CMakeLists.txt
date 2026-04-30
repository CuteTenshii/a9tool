add_executable(injector main.cpp)
set_target_properties(injector PROPERTIES OUTPUT_NAME "a9inject")

# wmain requires the Unicode entry point under MinGW
if(MINGW)
    target_link_options(injector PRIVATE -municode)
endif()
