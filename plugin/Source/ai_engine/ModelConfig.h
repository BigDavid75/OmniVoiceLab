#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace omni::ai
{
/** Graph contract shared with ml/export_model.py. */
struct ModelConfig
{
    static constexpr double encoderSampleRate = 16000.0;
    static constexpr int encoderHop = 320;      // ContentVec: 50 frames/s
    static constexpr int encoderWindow = 400;   // CNN receptive field
    static constexpr int unitDim = 768;
    static constexpr int frameRate = 100;       // decoder frames/s (units upsampled x2)
    static constexpr int f0Hop = 160;           // @16 kHz -> 100 frames/s
    static constexpr double outputSampleRate = 48000.0;
    static constexpr int outputHop = 480;       // @48 kHz per decoder frame
    static constexpr int spkDim = 256;
    static constexpr float f0Min = 50.0f, f0Max = 1100.0f;
};

/** Built-in vocal models (names match the "morph_model" parameter choices). Used for range matching and
    by the DSP fallback renderer when no ONNX model is installed. */
struct VocalModel
{
    const char* name;
    float formant, bright, body, centerMidi;
};

inline constexpr VocalModel kVocalModels[] = {
    { "Honeyed Soul", 1.08f, 2.0f, 3.0f, 64.0f },
    { "Silk Falsetto", 1.30f, 5.0f, -3.0f, 72.0f },
    { "Gravel Baritone", 0.78f, -3.0f, 6.0f, 50.0f },
    { "Neon Choirboy", 1.42f, 6.0f, -5.0f, 74.0f },
    { "Velvet Alto", 1.15f, 0.0f, 2.0f, 62.0f },
    { "Synth Siren", 1.22f, 7.0f, -2.0f, 69.0f },
};
inline constexpr int kNumVocalModels = 6;

/** One entry of voices.json. */
struct VoiceEntry
{
    juce::String name;
    juce::File decoder;
    std::vector<float> embedding; // spkDim
    float centerMidi = 64.0f;
};

/** Parsed voices.json + resolved graph files. */
struct ModelSet
{
    juce::File directory, encoder;
    std::vector<VoiceEntry> voices;
    bool trained = false;

    bool isValid() const { return encoder.existsAsFile() && ! voices.empty(); }

    /** Finds a voice by name (case-insensitive), falling back to index modulo count. */
    const VoiceEntry& voiceFor (const juce::String& name, int index) const
    {
        for (const auto& v : voices)
            if (v.name.equalsIgnoreCase (name)) return v;
        return voices[(size_t) (index % (int) voices.size())];
    }

    static juce::Result load (const juce::File& dir, ModelSet& out)
    {
        const auto jsonFile = dir.getChildFile ("voices.json");
        if (! jsonFile.existsAsFile()) return juce::Result::fail ("voices.json not found in " + dir.getFullPathName());
        const auto json = juce::JSON::parse (jsonFile);
        if (json["format"].toString() != "omnivoice-rvc-v2") return juce::Result::fail ("voices.json: unsupported format");
        if ((int) json["unit_dim"] != ModelConfig::unitDim || (int) json["output_hop"] != ModelConfig::outputHop
            || (int) json["spk_dim"] != ModelConfig::spkDim || (int) json["output_sample_rate"] != (int) ModelConfig::outputSampleRate)
            return juce::Result::fail ("voices.json: graph dimensions do not match this plug-in build");

        ModelSet m;
        m.directory = dir;
        m.encoder = dir.getChildFile (json["encoder"].toString());
        m.trained = (bool) json["trained"];
        if (! m.encoder.existsAsFile()) return juce::Result::fail ("missing " + m.encoder.getFileName());
        if (auto* arr = json["voices"].getArray())
        {
            for (const auto& v : *arr)
            {
                VoiceEntry e;
                e.name = v["name"].toString();
                e.decoder = dir.getChildFile (v["decoder"].toString());
                e.centerMidi = (float) (double) v["f0_center_midi"];
                if (auto* emb = v["embedding"].getArray())
                    for (const auto& x : *emb) e.embedding.push_back ((float) (double) x);
                if ((int) e.embedding.size() != ModelConfig::spkDim) return juce::Result::fail ("voice '" + e.name + "': bad embedding size");
                if (! e.decoder.existsAsFile()) return juce::Result::fail ("missing " + e.decoder.getFileName());
                m.voices.push_back (std::move (e));
            }
        }
        if (m.voices.empty()) return juce::Result::fail ("voices.json lists no voices");
        out = std::move (m);
        return juce::Result::ok();
    }
};

/** Where the plug-in looks for models (first match wins). The user folder is created on demand. */
inline juce::File userModelDirectory()
{
   #if JUCE_MAC
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
   #else
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    return base.getChildFile ("Pulse Lab").getChildFile ("OmniVoice Lab").getChildFile ("Models");
}

inline juce::Array<juce::File> modelSearchPaths()
{
    juce::Array<juce::File> dirs;
    const auto env = juce::SystemStats::getEnvironmentVariable ("OMNIVOICE_MODEL_DIR", {});
    if (env.isNotEmpty()) dirs.add (juce::File (env));
    dirs.add (userModelDirectory());
    // <bundle>/Contents/Resources/Models (macOS) or a Models folder next to the binary
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    dirs.add (exe.getParentDirectory().getParentDirectory().getChildFile ("Resources").getChildFile ("Models"));
    dirs.add (exe.getParentDirectory().getChildFile ("Models"));
    return dirs;
}
} // namespace omni::ai
