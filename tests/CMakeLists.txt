add_executable(tp_tests
    CompressorEngineTests.cpp
    DelayEngineTests.cpp
    DelayLineTests.cpp
    DoublerEngineTests.cpp
    EnvelopeFilterTests.cpp
    FuzzTests.cpp
    LiveEngineTests.cpp
    LoudnessTests.cpp
    ModulationTests.cpp
    OfflineEngineTests.cpp
    OutputEqTests.cpp
    RatesTests.cpp
    ReverbEngineTests.cpp
    SignalsmithEngineTests.cpp
    ToneMatchTests.cpp
    TremoloTests.cpp)

target_link_libraries(tp_tests PRIVATE tp_core Catch2::Catch2WithMain)
# white-box tests of tp_core's internal parts (core/src)
target_include_directories(tp_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/src)

if(MSVC)
    target_compile_options(tp_tests PRIVATE /W4 /permissive-)
endif()

add_test(NAME tp_tests COMMAND tp_tests)

# Tests of the whole plugin (processor, sections, presets, saved state), without a host or a window.
set(PLUGIN_DIR ${CMAKE_SOURCE_DIR}/plugin)
juce_add_console_app(tp_plugin_tests PRODUCT_NAME "tp_plugin_tests")
target_sources(tp_plugin_tests PRIVATE
    PluginTests.cpp
    ${PLUGIN_DIR}/PluginProcessor.cpp
    ${PLUGIN_DIR}/PluginEditor.cpp
    ${PLUGIN_DIR}/DoublerView.cpp
    ${PLUGIN_DIR}/ReverbSection.cpp
    ${PLUGIN_DIR}/DelaySection.cpp
    ${PLUGIN_DIR}/CompressorSection.cpp
    ${PLUGIN_DIR}/CompressorPage.cpp
    ${PLUGIN_DIR}/CompressorDisplay.cpp
    ${PLUGIN_DIR}/EnvelopeFilterSection.cpp
    ${PLUGIN_DIR}/EnvelopeFilterPage.cpp
    ${PLUGIN_DIR}/FuzzSection.cpp
    ${PLUGIN_DIR}/FuzzPage.cpp
    ${PLUGIN_DIR}/TremoloSection.cpp
    ${PLUGIN_DIR}/TremoloPage.cpp
    ${PLUGIN_DIR}/OutputEqParams.cpp
    ${PLUGIN_DIR}/OutputEqView.cpp
    ${PLUGIN_DIR}/ReverbDisplay.cpp
    ${PLUGIN_DIR}/ReverbPage.cpp
    ${PLUGIN_DIR}/DelayPage.cpp
    ${PLUGIN_DIR}/DelayEchoView.cpp
    ${PLUGIN_DIR}/DelayFilterView.cpp
    ${PLUGIN_DIR}/DelayModPanel.cpp
    ${PLUGIN_DIR}/History.cpp
    ${PLUGIN_DIR}/MidiLearn.cpp
    ${PLUGIN_DIR}/Presets.cpp
    ${PLUGIN_DIR}/IrImport.cpp
    ${PLUGIN_DIR}/StudioPage.cpp
    ${PLUGIN_DIR}/StudioRender.cpp
    ${PLUGIN_DIR}/Toolbar.cpp)
target_include_directories(tp_plugin_tests PRIVATE ${PLUGIN_DIR})
target_compile_definitions(tp_plugin_tests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    "JucePlugin_Name=\"Guitar Tools\""
    "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
target_link_libraries(tp_plugin_tests PRIVATE
    tp_core
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    Catch2::Catch2WithMain)
add_test(NAME tp_plugin_tests COMMAND tp_plugin_tests)
