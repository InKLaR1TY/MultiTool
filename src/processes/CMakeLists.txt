file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_processes STATIC ${sources})
target_include_directories(mt_processes PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(mt_processes PUBLIC mt_shared PRIVATE advapi32 ntdll user32 version)
