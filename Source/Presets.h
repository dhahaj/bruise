#pragma once

#include <utility>
#include <vector>

namespace bru
{
/** A factory preset: every parameter not listed keeps its default value.
    Values are in the parameter's own units (0-10 dial, dB, the mode's choice index). */
struct Preset
{
    const char* name;
    const char* blurb;
    std::vector<std::pair<const char*, float>> values;
};

const std::vector<Preset>& factoryPresets();
} // namespace bru
