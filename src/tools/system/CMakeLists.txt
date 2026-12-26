file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_add_module(system ${sources} LIBS advapi32 crypt32 dnsapi dwmapi dxgi iphlpapi ole32 powrprof setupapi shcore shell32 user32 version winhttp wlanapi ws2_32 wtsapi32 bcrypt ntdll)
