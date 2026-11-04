#pragma once
// ONNX Runtime is loaded at runtime (juce::DynamicLibrary + OrtGetApiBase) instead of being linked:
//  * the plug-in still loads in the DAW when the runtime is missing (falls back to the DSP renderer);
//  * Windows never picks up the older system onnxruntime.dll from System32;
//  * one binary works with any ORT >= 1.16 shipped next to it.
// The ORT C++ wrapper is used with ORT_API_MANUAL_INIT, so Ort::InitApi() is called with the loaded API table.
#ifndef ORT_API_MANUAL_INIT
 #define ORT_API_MANUAL_INIT
#endif
#include <onnxruntime_cxx_api.h>
#include <juce_core/juce_core.h>

namespace omni::ai
{
class OnnxRuntime
{
public:
    /** Loads the shared library once per process. Thread-safe. */
    static OnnxRuntime& get();

    bool isAvailable() const noexcept { return api != nullptr; }
    const juce::String& getError() const noexcept { return error; }
    const juce::String& getVersion() const noexcept { return version; }
    const juce::File& getLibraryFile() const noexcept { return libraryFile; }
    Ort::Env& env() { return *environment; }

private:
    OnnxRuntime();
    static juce::StringArray libraryNames();

    juce::DynamicLibrary library;
    const OrtApi* api = nullptr;
    std::unique_ptr<Ort::Env> environment;
    juce::String error, version;
    juce::File libraryFile;
};
} // namespace omni::ai
