#pragma once

// The LV2 plug-in's ports. lv2/bruise.ttl.in describes the same ports to hosts; the tests check
// that the two (and the VST3 parameters) agree.

#include <cstdint>

namespace bru::lv2
{
inline constexpr const char* pluginUri = "urn:strayvoltage:bruise";

enum Port : uint32_t
{
    audioIn = 0,
    audioOut,
    gain,
    tone,
    level,
    mode,
    inTrim,
    outTrim,
    quality,
    latency,
    numPorts
};

/** A control input. Every symbol but quality is the VST3 parameter ID, so presets and sessions
    translate 1:1. quality replaces the VST3's HQ switch: the desktop plug-in always runs the circuit
    at High or Ultra, which a Raspberry Pi cannot do in real time. */
struct Control
{
    Port port;
    const char* symbol;
    float minimum, maximum, defaultValue;
    bool integer;
};

inline constexpr Control controls[] = {
    { gain,    "gain",      0.0f, 10.0f, 3.0f, false },
    { tone,    "tone",      0.0f, 10.0f, 5.0f, false },
    { level,   "level",     0.0f, 10.0f, 3.0f, false },
    { mode,    "mode",      0.0f,  1.0f, 0.0f, true },    // 0 Standard, 1 Custom
    { inTrim,  "inTrim",  -18.0f, 18.0f, 0.0f, false },
    { outTrim, "outTrim", -36.0f, 12.0f, 0.0f, false },
    { quality, "quality",   0.0f,  4.0f, 0.0f, true },    // 0 Auto, then Quality::low .. ultra + 1
};

inline constexpr int numControls = (int) (sizeof (controls) / sizeof (controls[0]));

/** The quality port's values, in order. */
inline constexpr const char* qualityLabels[] = { "Auto", "Low", "Medium", "High", "Ultra" };
} // namespace bru::lv2
