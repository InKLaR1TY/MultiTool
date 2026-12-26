file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(documents "${sources}" mt_documents)
set_tests_properties(documents PROPERTIES TIMEOUT 120)
