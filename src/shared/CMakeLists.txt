file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_shared STATIC ${sources})
target_include_directories(mt_shared PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_shared PRIVATE advapi32 shell32 ole32 user32)
add_dependencies(mt_shared mt_assets)

