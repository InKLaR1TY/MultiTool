cmake_minimum_required(VERSION 3.25)
project(MultiTool VERSION 0.5.3 LANGUAGES CXX RC)

if(NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "MultiTool requires the x64 MSVC toolchain for Windows.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_NO_SOURCE_LOCATION)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/WX;/permissive-;/Zc:preprocessor>")

add_custom_target(mt_assets
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${PROJECT_SOURCE_DIR}/assets" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets"
    VERBATIM
)

set(mt_app_resource "${PROJECT_SOURCE_DIR}/assets/icons/multitool.rc")
foreach(component IN ITEMS shared automation processes formats archive fonts engines graph input core text platform ui screen clip palette print documents data models ocr pdf sheets convert converters catalog worker cli shellmenu explorermenu web studio screenapp clipapp setup tools)
    add_subdirectory(src/${component})
endforeach()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests/framework)
    foreach(component IN ITEMS shared automation formats archive fonts engines graph input core text platform ui screen clip palette print documents data models ocr pdf sheets convert converters catalog worker cli shellmenu web studio setup tools_catalog tools_host tools_dev tools_files tools_system tools_helpers tools_auto)
        add_subdirectory(tests/${component})
    endforeach()
endif()

