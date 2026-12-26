file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(palette "${sources}" mt_palette_core)
add_dependencies(mt_test_palette mt-palette)
set_tests_properties(palette PROPERTIES TIMEOUT 60)
