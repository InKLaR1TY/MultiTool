mt_register_test(screen "screen_tests.cpp;view_tests.cpp" mt_screen d2d1 dwrite windowscodecs ole32 user32 gdi32)
target_compile_definitions(mt_test_screen PRIVATE "MT_FIXTURES=L\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures\"")
set_tests_properties(screen PROPERTIES TIMEOUT 60 ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
