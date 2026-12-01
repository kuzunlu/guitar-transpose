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
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx)

target_sources(TransposePlugin PRIVATE
    PluginProcessor.cpp)

target_compile_definitions(TransposePlugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(TransposePlugin
    PRIVATE
        tp_core
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
