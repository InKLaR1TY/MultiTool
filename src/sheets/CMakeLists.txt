add_library(mt_sheets STATIC printed.cpp sheets.cpp number.cpp xlsx.cpp ods.cpp html.cpp sqlite.cpp)
target_include_directories(mt_sheets PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_sheets PUBLIC mt_data mt_documents PRIVATE mt_formats)
