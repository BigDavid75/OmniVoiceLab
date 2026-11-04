# OmniVoice Lab plugin target (AU / VST3 / Standalone). Included from the repository root.

set(UI_DIST "${CMAKE_SOURCE_DIR}/dist")
if(NOT EXISTS "${UI_DIST}/index.html")
    message(FATAL_ERROR "Web UI not built. Run `npm ci && npm run build` in the repository root first (expected ${UI_DIST}/index.html).")
endif()

set(OMNI_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND OMNI_FORMATS AU)
endif()

juce_add_plugin(OmniVoiceLab
    PRODUCT_NAME "OmniVoice Lab"
    COMPANY_NAME "Pulse Lab"
    BUNDLE_ID "com.pulselab.omnivoicelab"
    PLUGIN_MANUFACTURER_CODE Plab
    PLUGIN_CODE Omvl
    FORMATS ${OMNI_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE
    VST3_CATEGORIES Fx "Pitch Shift"
    AU_MAIN_TYPE kAudioUnitType_Effect
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "OmniVoice Lab processes your microphone input in standalone mode."
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(OmniVoiceLab PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Params.cpp)

target_include_directories(OmniVoiceLab PRIVATE Source)

# Built web UI (index.html + hashed assets) embedded into the binary.
file(GLOB_RECURSE UI_FILES CONFIGURE_DEPENDS "${UI_DIST}/*")
juce_add_binary_data(OmniVoiceUI HEADER_NAME UIData.h NAMESPACE UIData SOURCES ${UI_FILES})
juce_add_binary_data(OmniVoiceShared HEADER_NAME SharedData.h NAMESPACE SharedData SOURCES "${CMAKE_SOURCE_DIR}/shared/params.json")
set_target_properties(OmniVoiceUI OmniVoiceShared PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(OmniVoiceLab PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1)

target_link_libraries(OmniVoiceLab
    PRIVATE
        OmniVoiceUI
        OmniVoiceShared
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---- offline DSP tests (cmake -DOMNI_BUILD_TESTS=ON) ----
option(OMNI_BUILD_TESTS "Build the OmniVoiceTests executable" OFF)
if(OMNI_BUILD_TESTS)
    juce_add_console_app(OmniVoiceTests PRODUCT_NAME "OmniVoiceTests")
    # Compiles the processor/DSP directly (no editor, no WebView) so tests run headless.
    target_sources(OmniVoiceTests PRIVATE Tests/DspTests.cpp Source/PluginProcessor.cpp Source/Params.cpp)
    target_include_directories(OmniVoiceTests PRIVATE Source)
    target_compile_definitions(OmniVoiceTests PRIVATE
        OMNI_HEADLESS=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JucePlugin_Name="OmniVoiceTests" JucePlugin_VersionString="${PROJECT_VERSION}")
    target_link_libraries(OmniVoiceTests PRIVATE OmniVoiceShared juce::juce_audio_processors juce::juce_dsp juce::juce_recommended_config_flags)
    enable_testing()
    add_test(NAME dsp COMMAND OmniVoiceTests)
endif()
