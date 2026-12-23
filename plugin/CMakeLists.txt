# The VST3 wrapper. Only plugin glue lives here; the DSP is in tp_core.
#
# Final identity (PLAN 16.1). Ableton groups plugins by COMPANY_NAME, so all of the user's plugins use "Kursat".
# Never change the two 4-letter codes after v0.1.0: the VST3 ID is made from them, and saved projects
# find the plugin by it.
juce_add_plugin(TransposePlugin
    COMPANY_NAME "Kursat"
    PRODUCT_NAME "Guitar Tools"
    BUNDLE_ID com.kursat.guitartools
    PLUGIN_MANUFACTURER_CODE Kuzu
    PLUGIN_CODE GtTl
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx)

target_sources(TransposePlugin PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
    DoublerView.cpp
    ReverbSection.cpp
    DelaySection.cpp
    CompressorSection.cpp
    CompressorPage.cpp
    CompressorDisplay.cpp
    EnvelopeFilterSection.cpp
    EnvelopeFilterPage.cpp
    FuzzSection.cpp
    FuzzPage.cpp
    TremoloSection.cpp
    TremoloPage.cpp
    OutputEqParams.cpp
    OutputEqView.cpp
    ReverbDisplay.cpp
    ReverbPage.cpp
    DelayPage.cpp
    DelayEchoView.cpp
    DelayFilterView.cpp
    DelayModPanel.cpp
    History.cpp
    MidiLearn.cpp
    Presets.cpp
    IrImport.cpp
    StudioPage.cpp
    StudioRender.cpp
    Toolbar.cpp)

target_compile_definitions(TransposePlugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(TransposePlugin
    PRIVATE
        tp_core
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# A tool that saves pictures of the editor (tools/screenshots). Off by default; never part of a release.
option(TP_SCREENSHOTS "Build the tool that saves pictures of the editor" OFF)
if(TP_SCREENSHOTS)
    juce_add_console_app(GuitarToolsScreenshot PRODUCT_NAME "GuitarToolsScreenshot")
    target_sources(GuitarToolsScreenshot PRIVATE
        ${CMAKE_SOURCE_DIR}/tools/screenshots/main.cpp
        PluginProcessor.cpp
        PluginEditor.cpp
        DoublerView.cpp
        ReverbSection.cpp
    DelaySection.cpp
    CompressorSection.cpp
    CompressorPage.cpp
    CompressorDisplay.cpp
    EnvelopeFilterSection.cpp
    EnvelopeFilterPage.cpp
    FuzzSection.cpp
    FuzzPage.cpp
    TremoloSection.cpp
    TremoloPage.cpp
    OutputEqParams.cpp
    OutputEqView.cpp
        ReverbDisplay.cpp
        ReverbPage.cpp
    DelayPage.cpp
    DelayEchoView.cpp
    DelayFilterView.cpp
    DelayModPanel.cpp
        History.cpp
        MidiLearn.cpp
        Presets.cpp
        IrImport.cpp
        StudioPage.cpp
        StudioRender.cpp
        Toolbar.cpp)
    target_include_directories(GuitarToolsScreenshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(GuitarToolsScreenshot PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        "JucePlugin_Name=\"Guitar Tools\""
        "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
    target_link_libraries(GuitarToolsScreenshot PRIVATE
        tp_core
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
