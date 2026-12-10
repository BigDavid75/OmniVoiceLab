#include "OnnxRuntimeLoader.h"

namespace omni::ai
{
OnnxRuntime& OnnxRuntime::get()
{
    static OnnxRuntime instance; // C++11 magic statics: thread-safe one-time init
    return instance;
}

juce::StringArray OnnxRuntime::libraryNames()
{
   #if JUCE_WINDOWS
    return { "onnxruntime.dll" };
   #elif JUCE_MAC
    return { "libonnxruntime.dylib", "libonnxruntime.1.20.1.dylib" };
   #else
    return { "libonnxruntime.so.1", "libonnxruntime.so", "libonnxruntime.so.1.20.1" };
   #endif
}

OnnxRuntime::OnnxRuntime()
{
   #if ! OMNI_WITH_ONNX
    error = "this build was compiled without ONNX Runtime (OMNI_WITH_ONNX=OFF)";
    return;
   #else
    // 1) next to the plug-in binary, 2) <bundle>/Contents/Frameworks (macOS), 3) <bundle>/Contents/Resources
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    juce::Array<juce::File> dirs { exe.getParentDirectory(),
                                   exe.getParentDirectory().getSiblingFile ("Frameworks"),
                                   exe.getParentDirectory().getSiblingFile ("Resources") };
    const auto envDir = juce::SystemStats::getEnvironmentVariable ("OMNIVOICE_ORT_DIR", {});
    if (envDir.isNotEmpty()) dirs.insert (0, juce::File (envDir));

    for (const auto& dir : dirs)
    {
        for (const auto& name : libraryNames())
        {
            const auto f = dir.getChildFile (name);
            if (f.existsAsFile() && library.open (f.getFullPathName()))
            {
                libraryFile = f;
                break;
            }
        }
        if (libraryFile != juce::File()) break;
    }

    if (libraryFile == juce::File())
    {
        error = "ONNX Runtime library not found next to the plug-in";
        return;
    }

    using GetApiBaseFn = const OrtApiBase* (ORT_API_CALL*) ();
    auto getApiBase = reinterpret_cast<GetApiBaseFn> (library.getFunction ("OrtGetApiBase"));
    if (getApiBase == nullptr)
    {
        error = "OrtGetApiBase not exported by " + libraryFile.getFileName();
        library.close();
        return;
    }

    const OrtApiBase* base = getApiBase();
    version = base->GetVersionString();
    api = base->GetApi (ORT_API_VERSION);
    if (api == nullptr)
    {
        error = "ONNX Runtime " + version + " is older than the API this plug-in was built against (" + juce::String (ORT_API_VERSION) + ")";
        library.close();
        return;
    }

    Ort::InitApi (api);
    try
    {
        environment = std::make_unique<Ort::Env> (ORT_LOGGING_LEVEL_WARNING, "OmniVoiceLab");
    }
    catch (const Ort::Exception& e)
    {
        error = e.what();
        api = nullptr;
    }
   #endif
}
} // namespace omni::ai
