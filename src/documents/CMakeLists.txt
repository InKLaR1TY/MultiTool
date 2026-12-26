file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_documents STATIC ${sources})
target_link_libraries(mt_documents PUBLIC mt_formats PRIVATE mt_print gdiplus ole32 shlwapi)
target_include_directories(mt_documents PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
