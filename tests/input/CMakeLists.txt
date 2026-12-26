file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(input "${sources}" mt_input)

