file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_library(mt_input STATIC ${sources})
target_include_directories(mt_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_input PUBLIC mt_shared)

