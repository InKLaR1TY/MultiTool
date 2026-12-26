file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_screen STATIC ${sources})
target_include_directories(mt_screen PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_screen PUBLIC mt_shared PRIVATE mt_ui d2d1 dwrite windowscodecs ole32 oleaut32 gdi32 user32 dwmapi shcore)
