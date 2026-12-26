file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(tools_system "${sources}" mt_tools_system)
set_tests_properties(tools_system PROPERTIES ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
