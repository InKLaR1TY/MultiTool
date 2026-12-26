add_library(mt-menu MODULE menu.cpp menu.def)
target_include_directories(mt-menu PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(mt-menu PRIVATE advapi32 ole32 shell32 shlwapi user32 runtimeobject)
set_target_properties(mt-menu PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/modules")
