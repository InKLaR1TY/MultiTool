file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(formats "${sources}" mt_formats)
target_compile_definitions(mt_test_formats PRIVATE MT_FORMATS_FIXTURES=L"${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set_tests_properties(formats PROPERTIES TIMEOUT 300)
