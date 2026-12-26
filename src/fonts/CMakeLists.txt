add_library(mt_fonts STATIC fonts.cpp sfnt.cpp info.cpp)
target_include_directories(mt_fonts PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_fonts PRIVATE mt_formats)
