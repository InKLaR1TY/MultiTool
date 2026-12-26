add_library(mt_worker_job STATIC job.cpp progress.cpp)
target_link_libraries(mt_worker_job PUBLIC mt_convert PRIVATE mt_automation d2d1 dwrite dwmapi shell32 comctl32)
target_include_directories(mt_worker_job PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.rc")
list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/job.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/progress.cpp")
add_executable(mt-worker WIN32 ${sources} "${mt_app_resource}")
target_include_directories(mt-worker PRIVATE "${PROJECT_SOURCE_DIR}/assets/icons")
target_link_libraries(mt-worker PRIVATE mt_worker_job mt_catalog mt_converters shell32)
add_dependencies(mt-worker mt_assets)

