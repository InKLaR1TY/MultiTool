file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(tools_dev "${sources}" mt_tools_dev)
