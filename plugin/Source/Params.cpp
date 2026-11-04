#include "Params.h"
#include "SharedData.h"

namespace omni
{
const std::vector<ParamDef>& paramDefs()
{
    static const std::vector<ParamDef> defs = [] {
        std::vector<ParamDef> out;
        const auto json = juce::JSON::parse (juce::String::fromUTF8 (SharedData::params_json, SharedData::params_jsonSize));
        for (const auto& p : *json["params"].getArray())
        {
            ParamDef d;
            d.id = p["id"].toString();
            d.name = p["name"].toString();
            d.type = p["type"].toString();
            if (d.type == "choice")
            {
                for (const auto& c : *p["choices"].getArray()) d.choices.add (c.toString());
                d.defaultValue = (float) d.choices.indexOf (p["default"].toString());
                d.max = (float) d.choices.size() - 1;
            }
            else if (d.type == "bool")
                d.defaultValue = (bool) p["default"] ? 1.0f : 0.0f;
            else if (d.type == "int")
            {
                d.min = (float) (int) p["min"];
                d.max = (float) (int) p["max"];
                d.defaultValue = (float) (int) p["default"];
            }
            else
                d.defaultValue = (float) (double) p["default"];
            out.push_back (d);
        }
        return out;
    }();
    return defs;
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& d : paramDefs())
    {
        const juce::ParameterID pid { d.id, 1 };
        if (d.type == "bool")
            layout.add (std::make_unique<juce::AudioParameterBool> (pid, d.name, d.defaultValue > 0.5f));
        else if (d.type == "choice")
            layout.add (std::make_unique<juce::AudioParameterChoice> (pid, d.name, d.choices, (int) d.defaultValue));
        else if (d.type == "int")
            layout.add (std::make_unique<juce::AudioParameterInt> (pid, d.name, (int) d.min, (int) d.max, (int) d.defaultValue));
        else
            layout.add (std::make_unique<juce::AudioParameterFloat> (pid, d.name, juce::NormalisableRange<float> (0.0f, 1.0f), d.defaultValue));
    }
    return layout;
}
} // namespace omni
