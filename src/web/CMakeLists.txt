add_library(mt_web STATIC page.cpp page.h window.cpp window.h module.h module_abi.h module_host.cpp module_host.h)
target_include_directories(mt_web PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.." PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_include_directories(mt_web SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/webview2/include")
target_link_libraries(mt_web PUBLIC mt_shared PRIVATE
    "${PROJECT_SOURCE_DIR}/third_party/webview2/lib/WebView2LoaderStatic.lib"
    advapi32 dwmapi ole32 shcore shlwapi user32 version)

add_library(mt_module STATIC module.h module_abi.h module_export.cpp module_export.h)
target_include_directories(mt_module PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_module PUBLIC mt_shared)
