file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_converters STATIC ${sources})
target_link_libraries(mt_converters PUBLIC mt_convert mt_automation PRIVATE mt_documents mt_formats mt_data mt_sheets mt_models mt_fonts mt_archive mt_pdf mt_ocr mt_print ole32 bcrypt gdi32 user32 windowsapp windowscodecs)
target_include_directories(mt_converters PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
