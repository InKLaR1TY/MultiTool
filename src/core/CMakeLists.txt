file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_executable(mt-core WIN32 ${sources} "${mt_app_resource}")
target_include_directories(mt-core PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_link_libraries(mt-core PRIVATE mt_shared mt_input mt_text mt_automation mt_convert advapi32 bcrypt oleaut32 gdi32 ole32 shell32 user32 wtsapi32)
