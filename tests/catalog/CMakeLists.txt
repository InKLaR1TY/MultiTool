file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(catalog "${sources}" mt_catalog mt_convert)
set_tests_properties(catalog PROPERTIES TIMEOUT 60 ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
add_dependencies(mt_test_catalog mt-worker mt_assets)
