#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** Everything on and around the pedal, drawn in code: the metal-flake enclosure, the cream
    knobs, the mode toggle, the stomp switch, the LED, jack plugs, cables and the board the
    pedal sits on. No image files.

    One light, up and to the left: raised parts are bright on their top-left edges and cast soft
    shadows down and to the right. */
namespace bru::ui::art
{
inline constexpr float lightX = -0.55f, lightY = -0.835f;

inline juce::Rectangle<float> circle (juce::Point<float> c, float r) noexcept
{
    return { c.x - r, c.y - r, 2.0f * r, 2.0f * r };
}

/** The point at 'radius' from 'centre', 'angle' radians clockwise from 12 o'clock. */
inline juce::Point<float> polar (juce::Point<float> c, float angle, float radius) noexcept
{
    return c + juce::Point<float> (std::sin (angle), -std::cos (angle)) * radius;
}

/** How squarely a surface whose outward direction is (nx, ny) faces the light: 0 .. 1. */
inline float facing (float nx, float ny) noexcept
{
    const float len = std::sqrt (nx * nx + ny * ny);
    return len > 1.0e-6f ? 0.5f + 0.5f * (nx * lightX + ny * lightY) / len : 0.5f;
}

/** A blurred shadow of a shape, offset away from the light. */
void shadow (juce::Graphics&, const juce::Path&, juce::Point<float> offset, float blur, float alpha);

//==============================================================================
/** The enclosure's paint: aluminium flakes in a tinted lacquer that runs from violet at the
    top to indigo at the bottom, like a fresh bruise. 'highlight' is where, in the image's own
    0..1 coordinates, the lamp's reflection sits; flakes near it are the ones that flash.
    Generate it at the size it will be drawn. */
juce::Image flakePaint (int width, int height, float pixelsPerUnit, juce::int64 seed, juce::Point<float> highlight);

/** The loop carpet of a pedalboard: dark, fibrous, very slightly blue. */
juce::Image boardCarpet (int width, int height, float pixelsPerUnit, juce::int64 seed);

/** The paint colour at a height down the enclosure, 0 = top, 1 = bottom. */
juce::Colour lacquer (float t) noexcept;

//==============================================================================
/** The die-cast enclosure seen from above: rounded painted edges, the flake top and its clear
    coat. 'top' is the flat face's clip path, returned for the printing that goes on it. */
juce::Path enclosure (juce::Graphics&, juce::Rectangle<float> body, float corner, const juce::Image& paint);

/** The clear coat over the printing: the lamp's soft reflection and a window's glint. Paint it
    after the printing, clipped to the face. */
void clearCoat (juce::Graphics&, juce::Rectangle<float> face);

/** The shadow the enclosure casts on the board. Paint before the cables. */
void enclosureShadow (juce::Graphics&, juce::Rectangle<float> body, float corner);

/** A cream fluted knob with a skirt and a dark pointer line, from above.
    'angle' is radians clockwise from 12 o'clock. */
void knob (juce::Graphics&, juce::Point<float> centre, float radius, float angle, bool hover);

/** The soft shadow a knob of this radius casts (paint it on the panel under the knob). */
void knobShadow (juce::Graphics&, juce::Point<float> centre, float radius);

/** A miniature bat-handle toggle from above: hex nut, threaded bushing and the lever thrown to
    the left or the right. 'size' is the nut's radius. */
void toggle (juce::Graphics&, juce::Point<float> centre, float size, bool right, bool hover);

/** A 3PDT stomp switch from above: washer, big hex nut, threaded bushing and the actuator. */
void footswitch (juce::Graphics&, juce::Point<float> centre, float radius, bool down, bool hover);

/** A 5 mm LED in a chrome bezel. 'lit' runs from 0 (off) to 1 (on). */
void led (juce::Graphics&, juce::Point<float> centre, float bezelRadius, float lit);

/** Light from the LED spilling onto the paint around it. */
void ledGlow (juce::Graphics&, juce::Point<float> centre, float bezelRadius, float lit);

/** A 1/4" jack plug lying on the board, plugged into a side jack. 'into' is the jack opening
    (where the plug disappears into the enclosure); the plug extends in direction 'dir' (a unit
    vector pointing away from the pedal). Returns the point where the cable leaves the boot. */
juce::Point<float> jackPlug (juce::Graphics&, juce::Point<float> into, juce::Point<float> dir, float size);

/** A 2.1 mm DC plug, same conventions. */
juce::Point<float> dcPlug (juce::Graphics&, juce::Point<float> into, juce::Point<float> dir, float size);

/** A cable lying on the board along 'path', 'thickness' wide, with its shadow. */
void cable (juce::Graphics&, const juce::Path& path, float thickness);

/** The nut and sleeve of a side-mounted jack where it pokes out of the enclosure wall. */
void jackNut (juce::Graphics&, juce::Point<float> at, juce::Point<float> dir, float size);

//==============================================================================
/** Small black trim knob for the utility strip. */
void trimKnob (juce::Graphics&, juce::Point<float> centre, float radius, float angle, bool hover);
} // namespace bru::ui::art
