file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_add_module(automation ${sources} LIBS mt_automation mt_convert mt_text mt_setup ole32 user32 shell32)
