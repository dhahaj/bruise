#pragma once

// What the LV2 plug-in's Auto quality means on the computer it runs on.
//
// The circuit model costs about a third of a cloud server core at the desktop rate (High), so a
// Raspberry Pi has to run it slower: a Pi 4 at Low, a Pi 5 at Medium (see the README for what each
// costs and how it sounds). The choice is made once, when the host loads the plug-in, from the
// board's name in the device tree and the processor cores listed in /proc/cpuinfo. Plain C++ with
// no JUCE, so the offline tests can check the rules with made-up files.

#include "dsp/Engine.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <string>

namespace bru::lv2
{
enum class Machine
{
    x86,     // a desktop or laptop processor: run as the VST3 does
    other    // anything else: decide from the board and the cores
};

#if defined (__x86_64__) || defined (_M_X64) || defined (__i386__) || defined (_M_IX86)
inline constexpr Machine thisMachine = Machine::x86;
#else
inline constexpr Machine thisMachine = Machine::other;
#endif

namespace detail
{
    inline bool contains (const std::string& text, const char* what) { return text.find (what) != std::string::npos; }

    /** The highest speed class among the cores in /proc/cpuinfo: 0 small cores (a Pi 4's),
        1 Cortex-A76 class (a Pi 5's) or unknown, 2 large server or Apple cores; -1 when no core
        is listed. */
    inline int fastestCores (const std::string& cpuinfo)
    {
        int best = -1, implementer = -1;
        size_t pos = 0;
        while (pos < cpuinfo.size())
        {
            size_t end = cpuinfo.find ('\n', pos);
            if (end == std::string::npos)
                end = cpuinfo.size();
            const std::string line = cpuinfo.substr (pos, end - pos);
            pos = end + 1;

            const size_t colon = line.find (':');
            if (colon == std::string::npos)
                continue;
            std::string key = line.substr (0, colon);
            while (! key.empty() && std::isspace ((unsigned char) key.back()))
                key.pop_back();
            const long value = std::strtol (line.c_str() + colon + 1, nullptr, 0);

            if (key == "CPU implementer")
                implementer = (int) value;
            else if (key == "CPU part")
            {
                int cls = 0;
                if (implementer == 0x61)   // Apple
                    cls = 2;
                else if (implementer == 0x41)   // Arm
                {
                    switch (value)
                    {
                        case 0xd03: case 0xd04: case 0xd05: case 0xd06:   // A53, A35, A55, A65
                        case 0xd07: case 0xd08: case 0xd09:               // A57, A72 (a Pi 4), A73
                        case 0xd46: case 0xd80:                           // A510, A520
                            cls = 0;
                            break;
                        case 0xd40: case 0xd48: case 0xd49: case 0xd4e:   // V1, X2, N2, X3
                        case 0xd4f: case 0xd82: case 0xd84: case 0xd85:   // V2, X4, V3, X925
                            cls = 2;
                            break;
                        default:   // A75, A76 (a Pi 5), N1, A77, A78, X1, A710 .. and anything newer
                            cls = 1;
                            break;
                    }
                }
                else
                {
                    cls = 1;   // another maker's core: nothing to go on
                }
                best = std::max (best, cls);
            }
        }
        return best;
    }
}

/** The quality Auto stands for, from the board name (/proc/device-tree/model, empty if there is
    none) and the text of /proc/cpuinfo. */
inline Quality pickQuality (Machine machine, const std::string& boardModel, const std::string& cpuinfo)
{
    using detail::contains;
    if (machine == Machine::x86)
        return Quality::high;

    // A Pi's /proc/cpuinfo names the board too ("Model : Raspberry Pi ..."), in case the device
    // tree cannot be read.
    const std::string board = boardModel + "\n" + cpuinfo;
    if (contains (board, "Raspberry Pi"))
    {
        const bool pi5Class = contains (board, "Raspberry Pi 5") || contains (board, "Compute Module 5");   // 5, 500, CM5
        return pi5Class ? Quality::medium : Quality::low;
    }

    switch (detail::fastestCores (cpuinfo))
    {
        case 0:  return Quality::low;
        case 2:  return Quality::high;
        default: return Quality::medium;   // a mid-sized core, or nothing to go on
    }
}

/** Reads up to 64 KiB of a text file; empty if it cannot be read. Not for the audio thread. */
inline std::string readTextFile (const char* path)
{
    std::string text;
    if (auto* f = std::fopen (path, "rb"))
    {
        char buf[4096];
        size_t got = 0;
        while (text.size() < 65536 && (got = std::fread (buf, 1, sizeof (buf), f)) > 0)
            text.append (buf, got);
        std::fclose (f);
    }
    // The device tree's strings end in NUL; keep only the text before it.
    const auto nul = text.find ('\0');
    return nul == std::string::npos ? text : text.substr (0, nul);
}

/** Auto's quality on this computer. */
inline Quality autoQuality()
{
    if constexpr (thisMachine == Machine::x86)
        return Quality::high;

    std::string model = readTextFile ("/proc/device-tree/model");
    if (model.empty())
        model = readTextFile ("/sys/firmware/devicetree/base/model");
    return pickQuality (thisMachine, model, readTextFile ("/proc/cpuinfo"));
}
} // namespace bru::lv2
