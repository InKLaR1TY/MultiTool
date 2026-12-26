file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(worker "${sources}" mt_worker_job)
set_tests_properties(worker PROPERTIES TIMEOUT 60 ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
add_dependencies(mt_test_worker mt-worker)

