
cmake_minimum_required(VERSION 3.22)

project(pkDist VERSION 0.1.0)

enable_testing()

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

set(PKDIST_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PKDIST_BUILD_TIMESTAMP_HEADER "${PKDIST_GENERATED_DIR}/BuildTimestamp.h")

add_custom_target(pkDist_build_timestamp
    COMMAND ${CMAKE_COMMAND}
            "-DOUTPUT_FILE=${PKDIST_BUILD_TIMESTAMP_HEADER}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateBuildTimestamp.cmake"
    BYPRODUCTS "${PKDIST_BUILD_TIMESTAMP_HEADER}"
    VERBATIM
)

add_dependencies(pkDist pkDist_build_timestamp)
target_include_directories(pkDist PRIVATE "${PKDIST_GENERATED_DIR}")

target_sources(pkDist
    PRIVATE
        PluginEditor.cpp
        PluginProcessor.cpp
)

add_executable(pkDist_transfer_curve_tests tests/TransferCurveTests.cpp)
target_compile_features(pkDist_transfer_curve_tests PRIVATE cxx_std_17)
add_test(NAME pkDist_transfer_curve_tests COMMAND pkDist_transfer_curve_tests)

target_compile_definitions(pkDist
    PUBLIC
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(pkDist
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

add_executable(pkDist_audio_safety_tests tests/AudioProcessingSafetyTests.cpp)
target_compile_features(pkDist_audio_safety_tests PRIVATE cxx_std_17)
target_link_libraries(pkDist_audio_safety_tests PRIVATE pkDist juce::juce_audio_utils juce::juce_dsp)
add_test(NAME pkDist_audio_safety_tests COMMAND pkDist_audio_safety_tests)

add_custom_command(TARGET pkDist_VST3 POST_BUILD
    COMMAND /usr/bin/codesign --force --sign -
            "$<TARGET_BUNDLE_DIR:pkDist_VST3>"
    VERBATIM
)
