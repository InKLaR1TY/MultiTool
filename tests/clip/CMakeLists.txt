mt_register_test(clip clip_tests.cpp mt_clip mt_screen gdi32 ole32 shell32 user32)
set_tests_properties(clip PROPERTIES TIMEOUT 120 ENVIRONMENT "MULTITOOL_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/isolated-data")
