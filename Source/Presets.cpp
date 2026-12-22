#include "Presets.h"
#include "Parameters.h"

namespace bru
{
const std::vector<Preset>& factoryPresets()
{
    using namespace pid;
    constexpr float standard = 0.0f, custom = 1.0f;
    static const std::vector<Preset> presets {
        { "Init", "Gain at 3, tone at noon, level at 3 for about unity, Standard mode. Start here.", {} },

        { "Bruise Control", "The always-on setting: a little hair, a little push, and it never takes its foot off the gas.",
          { { gain, 2.0f }, { tone, 5.5f }, { level, 3.8f }, { mode, standard } } },

        { "Shrinking Violet", "Gain all the way down. Nearly clean, slightly shy, still has opinions.",
          { { gain, 0.0f }, { tone, 5.0f }, { level, 4.3f }, { mode, standard } } },

        { "Twelve Bar Tab", "Edge-of-breakup rhythm that cleans up when you roll the guitar back. Runs a tab at the bar.",
          { { gain, 4.5f }, { tone, 5.0f }, { level, 2.9f }, { mode, standard } } },

        { "Black and Blue", "Custom mode's thicker mids and smoother top: a crunch with a bit of a shiner.",
          { { gain, 6.0f }, { tone, 4.5f }, { level, 2.5f }, { mode, custom } } },

        { "Juke Joint", "Raw and forward, for small rooms with low ceilings and lower standards.",
          { { gain, 5.5f }, { tone, 6.0f }, { level, 2.6f }, { mode, standard } } },

        { "Ultraviolet", "Extra bite for dark humbuckers and darker amps.",
          { { gain, 4.0f }, { tone, 8.0f }, { level, 2.7f }, { mode, standard } } },

        { "Ice Pack", "Tone rolled back to soothe bright single coils and sore ears.",
          { { gain, 5.0f }, { tone, 2.5f }, { level, 2.8f }, { mode, custom } } },

        { "Sore Thumb", "A lead tone that sticks out like one.",
          { { gain, 7.0f }, { tone, 6.5f }, { level, 2.5f }, { mode, custom } } },

        { "Purple Prose", "Long, sustained, flowery solos. Heavy on the adjectives.",
          { { gain, 8.0f }, { tone, 5.0f }, { level, 2.3f }, { mode, custom } } },

        { "Knuckle Sandwich", "Gain flat out. Not subtle, not sorry.",
          { { gain, 10.0f }, { tone, 5.5f }, { level, 2.1f }, { mode, standard } } },

        { "Walking Wounded", "Every knob on 10, in Custom. Ice your ears afterwards.",
          { { gain, 10.0f }, { tone, 10.0f }, { level, 10.0f }, { mode, custom }, { outTrim, -31.0f } } },
    };
    return presets;
}
} // namespace bru
