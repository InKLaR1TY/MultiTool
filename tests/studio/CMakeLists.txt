file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
set(studio "${PROJECT_SOURCE_DIR}/src/studio")
mt_register_test(studio "${sources};${studio}/protocol.cpp;${studio}/operations.cpp;${studio}/modules.cpp"
    mt_shared mt_automation mt_clip mt_convert mt_shellmenu mt_setup ole32 oleaut32 version advapi32 shell32)
target_compile_definitions(mt_test_studio PRIVATE MT_VERSION="0")
target_include_directories(mt_test_studio PRIVATE "${studio}")
add_dependencies(mt_test_studio mt-studio)
