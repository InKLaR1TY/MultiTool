file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_add_module(files ${sources} LIBS ole32 shell32 bcrypt advapi32 user32 normaliz shlwapi mpr rstrtmgr mt_processes)
