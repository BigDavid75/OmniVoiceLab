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
    NEEDS_MIDI_INPUT TRUE # Auto-Tune: MIDI target notes
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE
    VST3_CATEGORIES Fx "Pitch Shift"
    AU_MAIN_TYPE kAudioUnitType_MusicEffect # effect with MIDI input (Logic: MIDI-controlled effects / sidechain MIDI)
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "OmniVoice Lab processes your microphone input in standalone mode."
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(OmniVoiceLab PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Params.cpp
    Source/ai_engine/OnnxRuntimeLoader.cpp
    Source/ai_engine/VoiceConversionEngine.cpp
    Source/AutoTune/DSP/PitchDetector.cpp
    Source/AutoTune/DSP/PitchShifterEngine.cpp
    Source/AutoTune/DSP/AutoQuantizer.cpp
    Source/AutoTune/DSP/VibratoLFO.cpp
    Source/AutoTune/DSP/AutoTuneEngine.cpp
    Source/AutoTune/Graph/GraphTimelineData.cpp
    Source/AutoTune/UI/CustomLookAndFeel.cpp
    Source/AutoTune/UI/AutoModeView.cpp
    Source/AutoTune/UI/GraphEditorComponent.cpp
    Source/AutoTune/UI/GraphModeView.cpp
    Source/AutoTune/UI/AutoTuneEditorComponent.cpp)

target_include_directories(OmniVoiceLab PRIVATE Source)

# ---- ONNX Runtime (Metamorph AI engine) ----
# The prebuilt ORT release for this platform is downloaded at configure time. The plug-in compiles against
# its headers and loads the shared library at runtime (see ai_engine/OnnxRuntimeLoader.h); the library is
# copied into every plug-in bundle after the build. Override with -DOMNI_ORT_ROOT=/path/to/onnxruntime.
set(OMNI_ORT_VERSION 1.20.1)
if(NOT OMNI_ORT_ROOT)
    if(APPLE)
        set(_ort_pkg "onnxruntime-osx-universal2-${OMNI_ORT_VERSION}.tgz")
    elseif(WIN32)
        set(_ort_pkg "onnxruntime-win-x64-${OMNI_ORT_VERSION}.zip")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        set(_ort_pkg "onnxruntime-linux-aarch64-${OMNI_ORT_VERSION}.tgz")
    else()
        set(_ort_pkg "onnxruntime-linux-x64-${OMNI_ORT_VERSION}.tgz")
    endif()
    FetchContent_Declare(onnxruntime_pkg
        URL "https://github.com/microsoft/onnxruntime/releases/download/v${OMNI_ORT_VERSION}/${_ort_pkg}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(onnxruntime_pkg)
    set(OMNI_ORT_ROOT "${onnxruntime_pkg_SOURCE_DIR}")
endif()

add_library(onnxruntime_headers INTERFACE)
target_include_directories(onnxruntime_headers SYSTEM INTERFACE "${OMNI_ORT_ROOT}/include")

if(APPLE)
    file(GLOB OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/libonnxruntime.${OMNI_ORT_VERSION}.dylib")
    set(_ort_dest_name "libonnxruntime.dylib")
elseif(WIN32)
    set(OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/onnxruntime.dll")
    set(_ort_dest_name "onnxruntime.dll")
else()
    file(GLOB OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/libonnxruntime.so.${OMNI_ORT_VERSION}")
    set(_ort_dest_name "libonnxruntime.so.1")
endif()

# Copy the runtime next to each built format's binary (macOS: <bundle>/Contents/Frameworks).
function(omni_bundle_ort format_target)
    if(NOT TARGET ${format_target})
        return()
    endif()
    get_target_property(_is_bundle ${format_target} BUNDLE)
    if(APPLE AND _is_bundle)
        set(_dir "$<TARGET_BUNDLE_CONTENT_DIR:${format_target}>/Frameworks")
    else()
        set(_dir "$<TARGET_FILE_DIR:${format_target}>")
    endif()
    add_custom_command(TARGET ${format_target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OMNI_ORT_RUNTIME}" "${_dir}/${_ort_dest_name}"
        VERBATIM)
endfunction()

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
        onnxruntime_headers
        signalsmith-stretch
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

foreach(_fmt VST3 AU Standalone)
    omni_bundle_ort(OmniVoiceLab_${_fmt})
endforeach()

# ---- offline DSP tests (cmake -DOMNI_BUILD_TESTS=ON) ----
option(OMNI_BUILD_TESTS "Build the OmniVoiceTests executable" OFF)
if(OMNI_BUILD_TESTS)
    juce_add_console_app(OmniVoiceTests PRODUCT_NAME "OmniVoiceTests")
    # Compiles the processor/DSP directly (no editor, no WebView) so tests run headless.
    target_sources(OmniVoiceTests PRIVATE Tests/DspTests.cpp Source/PluginProcessor.cpp Source/Params.cpp
        Source/ai_engine/OnnxRuntimeLoader.cpp Source/ai_engine/VoiceConversionEngine.cpp
    Source/AutoTune/DSP/PitchDetector.cpp
    Source/AutoTune/DSP/PitchShifterEngine.cpp
    Source/AutoTune/DSP/AutoQuantizer.cpp
    Source/AutoTune/DSP/VibratoLFO.cpp
    Source/AutoTune/DSP/AutoTuneEngine.cpp
    Source/AutoTune/Graph/GraphTimelineData.cpp)
    target_include_directories(OmniVoiceTests PRIVATE Source)
    target_compile_definitions(OmniVoiceTests PRIVATE
        OMNI_HEADLESS=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="OmniVoiceTests" JucePlugin_VersionString="${PROJECT_VERSION}")
    target_link_libraries(OmniVoiceTests PRIVATE OmniVoiceShared onnxruntime_headers signalsmith-stretch juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_recommended_config_flags)
    omni_bundle_ort(OmniVoiceTests)
    enable_testing()
    add_test(NAME dsp COMMAND OmniVoiceTests)
endif()
