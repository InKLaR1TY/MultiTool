file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_test_framework STATIC ${sources})
target_include_directories(mt_test_framework PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
add_custom_target(mt_test_suite)

function(mt_register_test component sources)
    set(test_target mt_test_${component})
    add_executable(${test_target} ${sources})
    target_link_libraries(${test_target} PRIVATE mt_test_framework ${ARGN})
    add_test(NAME ${component} COMMAND ${test_target})
    set_tests_properties(${component} PROPERTIES TIMEOUT 20)
    add_dependencies(mt_test_suite ${test_target})
endfunction()

