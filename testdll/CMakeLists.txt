add_library(testdll SHARED dllmain.cpp)
target_link_options(testdll PRIVATE -static)
set_target_properties(testdll PROPERTIES OUTPUT_NAME "a9test" PREFIX "" SUFFIX ".dll")
