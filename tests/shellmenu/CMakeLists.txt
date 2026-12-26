file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(shellmenu "${sources}" mt_shellmenu advapi32 ole32 shell32 shlwapi user32)
set_tests_properties(shellmenu PROPERTIES TIMEOUT 900)

add_executable(mt_test_shell_worker WIN32 stub/worker.cpp)
add_dependencies(mt_test_shellmenu mt-shell mt-menu mt_test_shell_worker)
