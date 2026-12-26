file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_automation STATIC ${sources})
target_include_directories(mt_automation PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(mt_automation PUBLIC mt_shared PRIVATE bcrypt)
