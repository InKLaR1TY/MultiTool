file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(setup "${sources}" mt_setup ws2_32)
