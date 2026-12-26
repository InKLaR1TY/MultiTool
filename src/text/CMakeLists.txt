file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_library(mt_text STATIC ${sources})
target_include_directories(mt_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_text PUBLIC mt_shared PRIVATE normaliz)

