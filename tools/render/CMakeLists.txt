# Command-line renderer for the transpose engines (PLAN.md 8.1). Not part of a release.
add_executable(tp_render main.cpp)
target_link_libraries(tp_render PRIVATE tp_core)
