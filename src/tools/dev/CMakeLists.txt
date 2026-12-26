file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_add_module(dev ${sources} LIBS bcrypt crypt32 iphlpapi ole32 shell32 winhttp ws2_32 mt_formats)
