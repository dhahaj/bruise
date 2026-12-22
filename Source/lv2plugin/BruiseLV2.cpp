// Bruise as an LV2 plug-in.
//
// The same engine as the VST3 (Source/dsp), behind plain LV2 control ports, so hosts that never show
// a plug-in's own window, such as PiPedal on a Raspberry Pi, can drive every control. It is a mono
// pedal: one audio input, one audio output.
//
// The circuit model is heavy, so the HQ switch of the VST3 becomes a Quality choice here. Auto
// picks what the computer can run in real time (AutoQuality.h), once, when the host loads the
// plug-in; the other settings force a rate. Every quality is set up when the plug-in loads, so
// changing it while playing never allocates; the output ducks for a few milliseconds instead.
//
// It needs no host features at all. If the host passes urid:map and options, the maximum block
// length is read from them so the engine's buffers fit; otherwise a safe default is used, and
// longer blocks are split anyway. Nothing in run() allocates or locks.

#include "AutoQuality.h"
#include "Ports.h"
#include "dsp/Engine.h"

#include <lv2/atom/atom.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/options/options.h>
#include <lv2/urid/urid.h>

#include <cstring>
#include <memory>

namespace
{
using namespace bru::lv2;

constexpr int defaultMaxBlock = 4096;

/** The host's maximum (or else nominal) block length, if it tells us, clamped to something sane. */
int maxBlockFromHost (const LV2_Feature* const* features) noexcept
{
    const LV2_URID_Map* map = nullptr;
    const LV2_Options_Option* options = nullptr;

    for (int i = 0; features != nullptr && features[i] != nullptr; ++i)
    {
        if (std::strcmp (features[i]->URI, LV2_URID__map) == 0)
            map = static_cast<const LV2_URID_Map*> (features[i]->data);
        else if (std::strcmp (features[i]->URI, LV2_OPTIONS__options) == 0)
            options = static_cast<const LV2_Options_Option*> (features[i]->data);
    }

    if (map == nullptr || map->map == nullptr || options == nullptr)
        return defaultMaxBlock;

    const LV2_URID atomInt = map->map (map->handle, LV2_ATOM__Int);
    const LV2_URID maxLength = map->map (map->handle, LV2_BUF_SIZE__maxBlockLength);
    const LV2_URID nominalLength = map->map (map->handle, LV2_BUF_SIZE__nominalBlockLength);

    int found = 0;
    for (const auto* o = options; o->key != 0; ++o)
    {
        if (o->type != atomInt || o->size != sizeof (int32_t) || o->value == nullptr)
            continue;

        const int v = *static_cast<const int32_t*> (o->value);
        if (o->key == maxLength && v > 0)
        {
            found = v;
            break;
        }
        if (o->key == nominalLength && v > 0)
            found = v;
    }

    // Blocks longer than this are split by the engine, so a cap only bounds memory.
    return found > 0 ? juce::jlimit (16, 8192, found) : defaultMaxBlock;
}

struct Plugin
{
    bru::Engine engine;
    bru::Quality autoPick = bru::Quality::medium;
    const float* in = nullptr;
    float* out = nullptr;
    float* latencyOut = nullptr;
    const float* control[numPorts] {};

    /** A control's value, clamped to its range (and rounded, if it is a choice). A missing or
        non-finite value reads as the default. */
    float value (const Control& c) const noexcept
    {
        const float* p = control[c.port];
        if (p == nullptr || ! std::isfinite (*p))
            return c.defaultValue;
        const float v = juce::jlimit (c.minimum, c.maximum, *p);
        return c.integer ? std::round (v) : v;
    }

    bru::EngineParams params() const noexcept
    {
        bru::EngineParams e;
        for (const auto& c : controls)
        {
            const double v = value (c);
            switch (c.port)
            {
                case gain:    e.gain = v / 10.0; break;
                case tone:    e.tone = v / 10.0; break;
                case level:   e.level = v / 10.0; break;
                case mode:    e.custom = v >= 0.5; break;
                case inTrim:  e.inTrimDb = v; break;
                case outTrim: e.outTrimDb = v; break;
                case quality: e.quality = v < 0.5 ? autoPick : (bru::Quality) ((int) v - 1); break;
                case audioIn: case audioOut: case latency: case numPorts: break;
            }
        }
        return e;
    }
};

LV2_Handle instantiate (const LV2_Descriptor*, double rate, const char*, const LV2_Feature* const* features)
{
    if (! (rate >= 8000.0 && rate <= 768000.0))   // also rejects NaN
        return nullptr;

    try
    {
        auto plugin = std::make_unique<Plugin>();
        plugin->autoPick = autoQuality();
        plugin->engine.prepare (rate, maxBlockFromHost (features), plugin->autoPick);
        return plugin.release();
    }
    catch (...)
    {
        return nullptr;
    }
}

void connectPort (LV2_Handle handle, uint32_t port, void* data)
{
    auto& p = *static_cast<Plugin*> (handle);

    switch (port)
    {
        case audioIn:  p.in = static_cast<const float*> (data); break;
        case audioOut: p.out = static_cast<float*> (data); break;
        case latency:  p.latencyOut = static_cast<float*> (data); break;
        default:
            if (port < numPorts)
                p.control[port] = static_cast<const float*> (data);
            break;
    }
}

void activate (LV2_Handle handle)
{
    static_cast<Plugin*> (handle)->engine.reset();
}

void run (LV2_Handle handle, uint32_t numFrames)
{
    auto& p = *static_cast<Plugin*> (handle);

    if (numFrames > 0 && p.in != nullptr && p.out != nullptr)
    {
        juce::ScopedNoDenormals noDenormals;

        // The engine works in place. Hosts may hand us the same buffer for both ports.
        if (p.out != p.in)
            std::memmove (p.out, p.in, numFrames * sizeof (float));

        const auto params = p.params();
        constexpr uint32_t chunk = 1u << 16;
        for (uint32_t start = 0; start < numFrames; start += chunk)
        {
            float* io[1] = { p.out + start };
            p.engine.process (io, 1, 1, (int) std::min (chunk, numFrames - start), params);
        }
    }

    if (p.latencyOut != nullptr)
        *p.latencyOut = (float) p.engine.getLatencySamples();
}

void deactivate (LV2_Handle) {}

void cleanup (LV2_Handle handle)
{
    delete static_cast<Plugin*> (handle);
}

const void* extensionData (const char*)
{
    return nullptr;
}

const LV2_Descriptor descriptor {
    pluginUri, instantiate, connectPort, activate, run, deactivate, cleanup, extensionData
};
} // namespace

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor (uint32_t index)
{
    return index == 0 ? &descriptor : nullptr;
}
