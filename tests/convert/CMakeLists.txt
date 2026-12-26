file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(convert "${sources}" mt_convert)
set_tests_properties(convert PROPERTIES TIMEOUT 600 ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
add_dependencies(mt_test_convert mt_assets)

