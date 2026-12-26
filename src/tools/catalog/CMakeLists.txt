file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_tool_actions STATIC ${sources})
target_include_directories(mt_tool_actions PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(mt_tool_actions PUBLIC mt_shared)
