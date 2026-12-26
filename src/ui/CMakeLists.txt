file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_library(mt_ui STATIC ${sources})
target_include_directories(mt_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_ui PUBLIC mt_shared PRIVATE d2d1 dwrite windowscodecs ole32 gdi32)

