file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(cli "${sources}" mt_cli mt_convert ole32)
set_tests_properties(cli PROPERTIES ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
add_dependencies(mt_test_cli mt mt-worker)
