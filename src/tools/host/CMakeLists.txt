file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
add_library(mt_tools_host STATIC ${sources})
target_include_directories(mt_tools_host PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(mt_tools_host PUBLIC mt_shared mt_web PRIVATE gdi32 ole32 shell32 user32)

add_executable(mt-tools WIN32 main.cpp "${mt_app_resource}")
target_include_directories(mt-tools PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_link_libraries(mt-tools PRIVATE mt_tools_host)
add_dependencies(mt-tools mt_assets mt-files mt-system mt-dev mt-helpers mt-automation)
set(tools_dist "${PROJECT_SOURCE_DIR}/tools-ui/dist")
if(EXISTS "${tools_dist}/index.html")
    add_custom_target(mt_tools_assets
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tools-ui"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${tools_dist}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tools-ui"
        VERBATIM
    )
    add_dependencies(mt-tools mt_tools_assets)
endif()
