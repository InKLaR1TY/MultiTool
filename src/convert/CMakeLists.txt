file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_library(mt_convert STATIC ${sources})
target_include_directories(mt_convert PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_convert PUBLIC mt_shared mt_graph PRIVATE windowscodecs bcrypt ole32)

