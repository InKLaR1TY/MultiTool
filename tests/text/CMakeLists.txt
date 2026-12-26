file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(text "${sources}" mt_text)

