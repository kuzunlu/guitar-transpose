add_executable(tp_tests
    DelayEngineTests.cpp
    DelayLineTests.cpp
    DoublerEngineTests.cpp
    ModulationTests.cpp
    RatesTests.cpp
    ReverbEngineTests.cpp
    SignalsmithEngineTests.cpp)

target_link_libraries(tp_tests PRIVATE tp_core Catch2::Catch2WithMain)
# white-box tests of tp_core's internal parts (core/src)
target_include_directories(tp_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/src)

if(MSVC)
    target_compile_options(tp_tests PRIVATE /W4 /permissive-)
endif()

add_test(NAME tp_tests COMMAND tp_tests)
