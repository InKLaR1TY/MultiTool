file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(tools_host "${sources}" mt_tools_host)
set_tests_properties(tools_host PROPERTIES ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
add_dependencies(mt_test_tools_host mt-tools mt-helpers)
