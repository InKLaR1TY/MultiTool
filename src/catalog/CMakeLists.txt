file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_catalog STATIC ${sources})
target_include_directories(mt_catalog PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_catalog PUBLIC mt_graph mt_shared PRIVATE mt_text mt_screen mt_convert mt_tool_actions)
