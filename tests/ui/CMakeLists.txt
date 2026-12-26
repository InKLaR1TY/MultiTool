file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(ui "${sources}" mt_ui)
