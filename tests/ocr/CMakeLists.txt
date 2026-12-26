mt_register_test(ocr "layout_tests.cpp" mt_ocr)

add_executable(mt_test_ocr_engine engine_tests.cpp)
target_link_libraries(mt_test_ocr_engine PRIVATE mt_ocr gdi32)
add_dependencies(mt_test_suite mt_test_ocr_engine)
foreach(language IN ITEMS en ru mixed control)
    add_test(NAME ocr_engine_${language} COMMAND mt_test_ocr_engine ${language})
    set_tests_properties(ocr_engine_${language} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25)
endforeach()
