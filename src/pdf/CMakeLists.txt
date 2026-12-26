add_library(mt_pdf STATIC files.cpp pdfium.cpp image.cpp reading.cpp editing.cpp qpdf.cpp)
target_include_directories(mt_pdf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_pdf PUBLIC mt_ocr mt_shared PRIVATE mt_formats windowscodecs ole32)
