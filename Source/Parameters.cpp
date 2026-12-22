#include "Parameters.h"

namespace bru
{
using APF = juce::AudioParameterFloat;
using APB = juce::AudioParameterBool;
using APC = juce::AudioParameterChoice;
using FA  = juce::AudioParameterFloatAttributes;
using BA  = juce::AudioParameterBoolAttributes;

namespace
{
    constexpr int version = 1;

    juce::ParameterID id (const char* name) { return { name, version }; }

    // The pedal's knobs read 0 to 10, like the markings round them.
    juce::String dial (float v, int) { return juce::String (v, 1); }
    juce::String db (float v, int)
    {
        const auto r = std::abs (v) < 0.05f ? 0.0f : v;
        return (r > 0 ? "+" : "") + juce::String (r, 1) + " dB";
    }

    float parseNumber (const juce::String& text)
    {
        return text.trim().retainCharacters ("0123456789.-+").getFloatValue();
    }

    std::unique_ptr<APF> makeFloat (const char* name, const juce::String& label, juce::NormalisableRange<float> range,
                                    float def, juce::String (*toText) (float, int), const juce::String& unit = {})
    {
        return std::make_unique<APF> (id (name), label, range, def,
                                      FA().withStringFromValueFunction (toText)
                                          .withValueFromStringFunction ([] (const juce::String& t) { return parseNumber (t); })
                                          .withLabel (unit));
    }

    std::unique_ptr<APF> makeDial (const char* name, const juce::String& label, float def)
    {
        return makeFloat (name, label, { 0.0f, 10.0f, 0.01f }, def, dial);
    }

    std::unique_ptr<APB> makeBool (const char* name, const juce::String& label, bool def, bool automatable = true)
    {
        return std::make_unique<APB> (id (name), label, def, BA().withAutomatable (automatable));
    }
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // In signal-flow order
    layout.add (makeFloat (pid::inTrim, "Input Trim", { -18.0f, 18.0f, 0.01f }, 0.0f, db, "dB"));
    layout.add (makeDial (pid::gain, "Gain", 3.0f));
    layout.add (makeDial (pid::tone, "Tone", 5.0f));
    layout.add (makeDial (pid::level, "Level", 3.0f));
    layout.add (std::make_unique<APC> (id (pid::mode), "Mode", juce::StringArray { "Standard", "Custom" }, (int) Mode::standard));
    layout.add (makeFloat (pid::outTrim, "Output Trim", { -36.0f, 12.0f, 0.01f }, 0.0f, db, "dB"));
    layout.add (makeBool (pid::hq, "HQ Mode", false, false));
    layout.add (makeBool (pid::bypass, "Bypass", false));

    return layout;
}
} // namespace bru
