file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(print "${sources}" mt_print)
set_tests_properties(print PROPERTIES TIMEOUT 120)
