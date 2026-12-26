file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_add_module(helpers ${sources} LIBS ole32 bcrypt user32 shell32 winhttp mt_screen mt_platform)
