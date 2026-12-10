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
    Source/AutoTune/UI/AutoTuneEditorComponent.cpp
    Source/Signature/SignatureChain.cpp
    Source/Signature/VocalAnalyzer.cpp
    Source/Signature/SignatureIntelligence.cpp
    Source/Signature/SignatureSession.cpp)

target_include_directories(OmniVoiceLab PRIVATE Source)

# ---- ONNX Runtime (Metamorph AI engine) ----
option(OMNI_WITH_ONNX "Build Metamorph's ONNX inference path (OFF: DSP fallback only, no ONNX Runtime download)" ON)
if(NOT OMNI_WITH_ONNX)
    message(STATUS "OMNI_WITH_ONNX=OFF: Metamorph AI inference compiled out (DSP fallback only)")
    add_library(onnxruntime_headers INTERFACE)
    target_compile_definitions(onnxruntime_headers INTERFACE OMNI_WITH_ONNX=0)
    set(OMNI_ORT_RUNTIME "")
else()
# The plug-in compiles against the ORT headers and loads the shared library at runtime
# (see ai_engine/OnnxRuntimeLoader.h); the library is copied into every plug-in bundle after the build.
#
#  * Default: Microsoft's official NuGet package Microsoft.ML.OnnxRuntime (immutable once published).
#    The GitHub release archives previously used here started returning 404, so they are not used.
#    Headers and per-platform runtimes are located by searching the package, not by fixed paths.
#  * Offline / custom: -DOMNI_ORT_ROOT=/path/to/onnxruntime (a GitHub-style package: include/ + lib/).
set(OMNI_ORT_VERSION 1.20.1 CACHE STRING "ONNX Runtime version (NuGet: Microsoft.ML.OnnxRuntime)")
set(OMNI_ORT_NUGET_URL "https://www.nuget.org/api/v2/package/Microsoft.ML.OnnxRuntime/${OMNI_ORT_VERSION}"
    CACHE STRING "Where to download the Microsoft.ML.OnnxRuntime .nupkg (a mirror or file:// URL also works)")

if(APPLE)
    set(_ort_dest_name "libonnxruntime.dylib")
elseif(WIN32)
    set(_ort_dest_name "onnxruntime.dll")
else()
    set(_ort_dest_name "libonnxruntime.so.1")
endif()

if(OMNI_ORT_ROOT)
    set(OMNI_ORT_INCLUDE_DIR "${OMNI_ORT_ROOT}/include")
    if(APPLE)
        file(GLOB OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/libonnxruntime.*.dylib")
    elseif(WIN32)
        set(OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/onnxruntime.dll")
    else()
        file(GLOB OMNI_ORT_RUNTIME "${OMNI_ORT_ROOT}/lib/libonnxruntime.so.*.*")
    endif()
else()
    set(_ort_dir "${CMAKE_BINARY_DIR}/_deps/onnxruntime-nuget-${OMNI_ORT_VERSION}")
    if(NOT EXISTS "${_ort_dir}/.extracted")
        set(_ort_pkg "${_ort_dir}.nupkg")
        message(STATUS "Downloading ONNX Runtime ${OMNI_ORT_VERSION} (NuGet)")
        file(DOWNLOAD "${OMNI_ORT_NUGET_URL}" "${_ort_pkg}"
             STATUS _ort_status TLS_VERIFY ON)
        list(GET _ort_status 0 _ort_code)
        if(NOT _ort_code EQUAL 0)
            list(GET _ort_status 1 _ort_msg)
            message(FATAL_ERROR "ONNX Runtime download failed (${_ort_msg}). Pass -DOMNI_ORT_ROOT=<local onnxruntime> to build offline.")
        endif()
        file(ARCHIVE_EXTRACT INPUT "${_ort_pkg}" DESTINATION "${_ort_dir}") # .nupkg is a zip; detected by content
        file(REMOVE "${_ort_pkg}")
        file(TOUCH "${_ort_dir}/.extracted")
    endif()

    file(GLOB_RECURSE _ort_headers "${_ort_dir}/*/onnxruntime_cxx_api.h")
    if(NOT _ort_headers)
        message(FATAL_ERROR "onnxruntime_cxx_api.h not found in the ONNX Runtime NuGet package (${_ort_dir})")
    endif()
    list(GET _ort_headers 0 _ort_header)
    get_filename_component(OMNI_ORT_INCLUDE_DIR "${_ort_header}" DIRECTORY)

    # find the core runtime library for a NuGet runtime identifier (skips the providers_shared helper)
    function(_omni_find_ort_lib rid out)
        file(GLOB _cands "${_ort_dir}/runtimes/${rid}/native/*")
        set(_found "")
        foreach(_c ${_cands})
            get_filename_component(_n "${_c}" NAME)
            if(_n MATCHES "^(lib)?onnxruntime\\.(dll|so|dylib)(\\.[0-9.]+)?$")
                set(_found "${_c}")
            endif()
        endforeach()
        set(${out} "${_found}" PARENT_SCOPE)
    endfunction()

    if(APPLE)
        _omni_find_ort_lib(osx-arm64 _ort_arm)
        _omni_find_ort_lib(osx-x64 _ort_x64)
        set(OMNI_ORT_RUNTIME "${_ort_dir}/libonnxruntime-universal.dylib")
        if(_ort_arm AND _ort_x64)
            if(NOT EXISTS "${OMNI_ORT_RUNTIME}")
                execute_process(COMMAND lipo -create "${_ort_arm}" "${_ort_x64}" -output "${OMNI_ORT_RUNTIME}" RESULT_VARIABLE _lipo)
                if(NOT _lipo EQUAL 0)
                    message(FATAL_ERROR "lipo failed to build a universal libonnxruntime.dylib")
                endif()
            endif()
        elseif(_ort_arm OR _ort_x64)
            set(OMNI_ORT_RUNTIME "${_ort_arm}${_ort_x64}")
            message(WARNING "Only one macOS ONNX Runtime slice found; Metamorph AI will use the DSP fallback on the other architecture")
        else()
            set(OMNI_ORT_RUNTIME "")
        endif()
    elseif(WIN32)
        _omni_find_ort_lib(win-x64 OMNI_ORT_RUNTIME)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        _omni_find_ort_lib(linux-arm64 OMNI_ORT_RUNTIME)
    else()
        _omni_find_ort_lib(linux-x64 OMNI_ORT_RUNTIME)
    endif()
endif()

if(NOT OMNI_ORT_RUNTIME OR NOT EXISTS "${OMNI_ORT_RUNTIME}")
    message(FATAL_ERROR "ONNX Runtime shared library for this platform not found (looked for it from ${OMNI_ORT_VERSION})")
endif()
message(STATUS "ONNX Runtime headers: ${OMNI_ORT_INCLUDE_DIR}")
message(STATUS "ONNX Runtime library: ${OMNI_ORT_RUNTIME}")

add_library(onnxruntime_headers INTERFACE)
target_include_directories(onnxruntime_headers SYSTEM INTERFACE "${OMNI_ORT_INCLUDE_DIR}")
target_compile_definitions(onnxruntime_headers INTERFACE OMNI_WITH_ONNX=1)
endif()

# Copy the runtime next to each built format's binary (macOS: <bundle>/Contents/Frameworks).
function(omni_bundle_ort format_target)
    if(NOT TARGET ${format_target} OR NOT OMNI_ORT_RUNTIME)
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
juce_add_binary_data(OmniVoiceShared HEADER_NAME SharedData.h NAMESPACE SharedData SOURCES
    "${CMAKE_SOURCE_DIR}/shared/params.json"
    "${CMAKE_SOURCE_DIR}/shared/signature_profiles.json")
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
    Source/AutoTune/Graph/GraphTimelineData.cpp
    Source/Signature/SignatureChain.cpp
    Source/Signature/VocalAnalyzer.cpp
    Source/Signature/SignatureIntelligence.cpp
    Source/Signature/SignatureSession.cpp)
    target_include_directories(OmniVoiceTests PRIVATE Source)
    target_compile_definitions(OmniVoiceTests PRIVATE
        OMNI_HEADLESS=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="OmniVoiceTests" JucePlugin_VersionString="${PROJECT_VERSION}")
    target_link_libraries(OmniVoiceTests PRIVATE OmniVoiceShared onnxruntime_headers signalsmith-stretch juce::juce_audio_processors juce::juce_audio_formats juce::juce_dsp juce::juce_recommended_config_flags)
    omni_bundle_ort(OmniVoiceTests)
    enable_testing()
    add_test(NAME dsp COMMAND OmniVoiceTests)
endif()
