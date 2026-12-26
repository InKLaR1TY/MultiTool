file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(tools_catalog "${sources}" mt_tool_actions)
