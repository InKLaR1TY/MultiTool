file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.inc")
add_library(mt_formats STATIC ${sources})
target_include_directories(mt_formats PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_formats PUBLIC mt_shared)
