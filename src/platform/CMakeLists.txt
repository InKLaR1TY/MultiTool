file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_library(mt_platform STATIC ${sources})
target_include_directories(mt_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_platform PUBLIC mt_shared PRIVATE advapi32 ole32 oleaut32 shell32 uiautomationcore uuid user32)

