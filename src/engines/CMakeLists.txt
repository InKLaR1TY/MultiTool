file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
add_library(mt_engines STATIC ${sources})
target_include_directories(mt_engines PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_engines PUBLIC mt_shared)
