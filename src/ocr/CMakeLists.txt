add_library(mt_ocr STATIC geometry.cpp image.cpp layout.cpp ocr.cpp)
target_include_directories(mt_ocr PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_ocr PRIVATE windowscodecs ole32 windowsapp)
