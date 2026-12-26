file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h")
mt_register_test(graph "${sources}" mt_graph)
