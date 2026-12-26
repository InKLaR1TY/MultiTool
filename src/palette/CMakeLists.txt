file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
add_library(mt_palette_core STATIC ${sources})
target_include_directories(mt_palette_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_palette_core PUBLIC mt_ui mt_text mt_screen mt_convert mt_automation mt_tool_actions mt_platform mt_shared
    PRIVATE comctl32 dwmapi gdi32 ole32 oleaut32 shcore shell32 uiautomationcore user32 uuid uxtheme)

add_executable(mt-palette WIN32 main.cpp "${mt_app_resource}")
target_include_directories(mt-palette PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_link_libraries(mt-palette PRIVATE mt_palette_core delayimp)
target_link_options(mt-palette PRIVATE /DELAYLOAD:uiautomationcore.dll /DELAYLOAD:uxtheme.dll /DELAYLOAD:comctl32.dll)
add_dependencies(mt-palette mt_assets)
