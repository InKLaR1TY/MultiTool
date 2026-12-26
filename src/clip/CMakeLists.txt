file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_clip STATIC ${sources})
target_include_directories(mt_clip PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_clip PUBLIC mt_shared PRIVATE mt_screen bcrypt crypt32 ole32 shell32 user32)
