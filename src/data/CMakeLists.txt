add_library(mt_data STATIC value.cpp yaml.cpp configuration.cpp xml.cpp table.cpp subtitles.cpp)
target_include_directories(mt_data PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
