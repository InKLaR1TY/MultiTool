file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(shared "${sources}" mt_shared)
target_compile_definitions(mt_test_shared PRIVATE MT_UI_ICON_SOURCE=L"${PROJECT_SOURCE_DIR}/docs/ui-icons.json")

set_tests_properties(shared PROPERTIES ENVIRONMENT_MODIFICATION "MULTITOOL_DATA_DIR=unset:")
