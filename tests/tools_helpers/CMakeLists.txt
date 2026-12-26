file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(tools_helpers "${sources}" mt_tools_helpers mt_screen)
target_compile_definitions(mt_test_tools_helpers PRIVATE "MT_FIXTURES=L\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures\"")
