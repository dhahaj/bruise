#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace bru
{
/** Stable parameter IDs. Never rename these once presets and sessions exist. */
namespace pid
{
    inline constexpr const char* gain    = "gain";
    inline constexpr const char* tone    = "tone";
    inline constexpr const char* level   = "level";
    inline constexpr const char* mode    = "mode";
    inline constexpr const char* inTrim  = "inTrim";
    inline constexpr const char* outTrim = "outTrim";
    inline constexpr const char* hq      = "hq";
    inline constexpr const char* bypass  = "bypass";
} // namespace pid

/** The mode toggle's positions, in the order of the parameter's choices. */
enum class Mode { standard = 0, custom = 1 };

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
} // namespace bru
