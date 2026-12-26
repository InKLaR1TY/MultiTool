file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
add_executable(mt-studio WIN32 ${sources} "${mt_app_resource}")
target_include_directories(mt-studio PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_link_libraries(mt-studio PRIVATE
    mt_shared mt_automation mt_web mt_clip mt_shellmenu mt_convert mt_setup ole32 oleaut32 version advapi32 shell32
)
target_compile_definitions(mt-studio PRIVATE MT_VERSION="${PROJECT_VERSION}")
set(studio_dist "${PROJECT_SOURCE_DIR}/studio-ui/dist")
if(EXISTS "${studio_dist}/index.html")
    add_custom_target(mt_studio_assets
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${studio_dist}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/studio-ui"
        VERBATIM
    )
    add_dependencies(mt-studio mt_studio_assets)
endif()
