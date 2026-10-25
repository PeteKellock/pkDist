
cmake_minimum_required(VERSION 3.22)

project(pkDist VERSION 0.1.0)

add_subdirectory(../JUCE JUCE)

juce_add_plugin(pkDist
    COMPANY_NAME "pk"
    PLUGIN_MANUFACTURER_CODE Pkll
    PLUGIN_CODE Pkd1
    FORMATS VST3
    PRODUCT_NAME "pkDist"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
)

target_compile_features(pkDist PRIVATE cxx_std_17)

target_sources(pkDist
    PRIVATE
        PluginEditor.cpp
        PluginProcessor.cpp
)

target_compile_definitions(pkDist
    PUBLIC
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(pkDist
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

add_custom_command(TARGET pkDist_VST3 POST_BUILD
    COMMAND /usr/bin/codesign --force --sign -
            "$<TARGET_BUNDLE_DIR:pkDist_VST3>"
    VERBATIM
)
