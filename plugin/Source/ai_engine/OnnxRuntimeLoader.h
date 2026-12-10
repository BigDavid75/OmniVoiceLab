#pragma once
// ONNX Runtime is loaded at runtime (juce::DynamicLibrary + OrtGetApiBase) instead of being linked:
//  * the plug-in still loads in the DAW when the runtime is missing (falls back to the DSP renderer);
//  * Windows never picks up the older system onnxruntime.dll from System32;
//  * one binary works with any ORT >= 1.16 shipped next to it.
// The ORT C++ wrapper is used with ORT_API_MANUAL_INIT, so Ort::InitApi() is called with the loaded API table.
//
// Builds configured with -DOMNI_WITH_ONNX=OFF compile the ONNX code out: the runtime then reports itself as
// unavailable and Metamorph uses its DSP fallback renderer.
#include <juce_core/juce_core.h>
#ifndef OMNI_WITH_ONNX
 #define OMNI_WITH_ONNX 1
#endif
#if OMNI_WITH_ONNX
 #ifndef ORT_API_MANUAL_INIT
  #define ORT_API_MANUAL_INIT
 #endif
 #include <onnxruntime_cxx_api.h>
#endif

namespace omni::ai
{
class OnnxRuntime
{
public:
    /** Loads the shared library once per process. Thread-safe. */
    static OnnxRuntime& get();

    const juce::String& getError() const noexcept { return error; }
    const juce::String& getVersion() const noexcept { return version; }
    const juce::File& getLibraryFile() const noexcept { return libraryFile; }
   #if OMNI_WITH_ONNX
    bool isAvailable() const noexcept { return api != nullptr; }
    Ort::Env& env() { return *environment; }
   #else
    bool isAvailable() const noexcept { return false; }
   #endif

private:
    OnnxRuntime();
    static juce::StringArray libraryNames();

    juce::DynamicLibrary library;
   #if OMNI_WITH_ONNX
    const OrtApi* api = nullptr;
    std::unique_ptr<Ort::Env> environment;
   #endif
    juce::String error, version;
    juce::File libraryFile;
};
} // namespace omni::ai
