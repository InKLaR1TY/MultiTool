add_library(mt_print STATIC print.cpp print.h)
target_include_directories(mt_print PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_include_directories(mt_print SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/webview2/include")
target_link_libraries(mt_print PUBLIC mt_shared
    PRIVATE "${PROJECT_SOURCE_DIR}/third_party/webview2/lib/WebView2LoaderStatic.lib" ole32 oleaut32 shlwapi version advapi32 user32)
