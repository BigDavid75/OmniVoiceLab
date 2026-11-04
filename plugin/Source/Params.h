#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace omni
{
/** Parameter definitions are loaded from shared/params.json (embedded as binary data),
    the same file the React UI uses, so IDs/ranges/defaults never drift apart. */
struct ParamDef
{
    juce::String id, name, type;
    juce::StringArray choices;
    float defaultValue = 0, min = 0, max = 1;
};

const std::vector<ParamDef>& paramDefs();
juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
} // namespace omni
