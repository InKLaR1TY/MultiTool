add_library(mt_archive STATIC archive.cpp paths.cpp process.cpp tar.cpp seven_zip.cpp zip.cpp)
target_include_directories(mt_archive PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_archive PUBLIC mt_formats mt_shared PRIVATE ole32)
