add_library(mt_models STATIC models.cpp stl.cpp obj.cpp ply.cpp gltf.cpp three_mf.cpp three_mf_read.cpp three_mf_write.cpp)
target_include_directories(mt_models PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(mt_models PRIVATE mt_formats)
