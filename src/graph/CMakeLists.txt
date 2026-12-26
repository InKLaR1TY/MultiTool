file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_graph STATIC ${sources})
target_include_directories(mt_graph PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_graph PUBLIC mt_engines)
