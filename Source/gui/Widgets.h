#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace bru::ui
{
using APVTS = juce::AudioProcessorValueTreeState;

/** Palette for everything that is not the pedal itself. */
namespace colours
{
    const juce::Colour strip     { 0xff141217 };
    const juce::Colour stripHi   { 0xff221f27 };
    const juce::Colour accent    { 0xffb99cf2 };   // lilac
    const juce::Colour accentDim { 0xff6c5a92 };
    const juce::Colour cream     { 0xfff1eadf };
    const juce::Colour creamDim  { 0xffa49cab };
    const juce::Colour ink       { 0xfff3ead6 };   // the pedal's printing
    const juce::Colour lamp      { 0xffffb21e };
    const juce::Colour meterLow  { 0xff8fd16a };
    const juce::Colour meterMid  { 0xffe8c75a };
    const juce::Colour meterHigh { 0xffff5a4a };
}

/** Rotation range shared by every knob: 7 o'clock to 5 o'clock, clockwise. */
inline constexpr float knobStart = juce::MathConstants<float>::pi * 7.0f / 6.0f;
inline constexpr float knobEnd   = knobStart + juce::MathConstants<float>::pi * 5.0f / 3.0f;

/** One of the pedal's three knobs. Drag up/down or round, scroll, double-click for the default.
    The value shows on a little tag underneath while you hover or turn it. */
class PedalKnob : public juce::Slider
{
public:
    PedalKnob (APVTS& state, const juce::String& paramID, float knobRadius);

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool hitTest (int x, int y) override;

    /** Where the knob's centre sits inside the component. */
    juce::Point<float> centre() const noexcept;

private:
    float radius;
    bool hover = false;
    std::unique_ptr<APVTS::SliderAttachment> attachment;
};

/** The stomp switch. Click to toggle the effect; it is bound to the Bypass parameter, so it is
    "down" (effect on) when Bypass is off. */
class Footswitch : public juce::Button
{
public:
    Footswitch (APVTS& state, const juce::String& bypassID);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    bool hitTest (int x, int y) override;

private:
    std::unique_ptr<APVTS::ButtonAttachment> attachment;
};

/** The status LED, with its light spilling onto the paint. */
class PedalLed : public juce::Component
{
public:
    explicit PedalLed (float bezelRadius) : bezel (bezelRadius) { setInterceptsMouseClicks (false, false); }
    void setLit (float amount);
    void paint (juce::Graphics&) override;

private:
    float bezel, lit = 1.0f;
};

/** The mode toggle: a miniature bat-handle switch, thrown left for Standard and right for
    Custom. Click it (or either printed name beside it) to throw it. */
class ModeToggle : public juce::Component, public juce::SettableTooltipClient
{
public:
    /** 'nutRadius' is the switch's size. Make the component wide enough to cover the printed
        names either side of it: a click beside the switch picks that side. */
    ModeToggle (APVTS& state, const juce::String& paramID, float nutRadius);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hover = false; repaint(); }

    bool isCustom() const noexcept { return custom; }

private:
    float nut;
    bool custom = false, hover = false;
    juce::ParameterAttachment attachment;
};

/** A small trim knob for the utility strip, with a caption and the value on hover. */
class TrimKnob : public juce::Slider
{
public:
    TrimKnob (APVTS& state, const juce::String& paramID, const juce::String& caption);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hover = false; repaint(); }

private:
    juce::String caption;
    bool hover = false;
    std::unique_ptr<APVTS::SliderAttachment> attachment;
};

/** A vertical LED ladder showing a peak level in dBFS. */
class LedMeter : public juce::Component, public juce::SettableTooltipClient
{
public:
    /** Feed the linear peak since the last call (from the editor's timer). */
    void push (float peak);
    void paint (juce::Graphics&) override;

private:
    float level = 0.0f, hold = 0.0f;
    int holdTicks = 0;
};

/** A latching strip button with a small lamp, bound to a bool parameter. */
class StripToggle : public juce::Button
{
public:
    StripToggle (APVTS& state, const juce::String& paramID, const juce::String& label);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    std::unique_ptr<APVTS::ButtonAttachment> attachment;
};

/** Plain text button for the strip (preset arrows). */
class StripButton : public juce::Button
{
public:
    explicit StripButton (const juce::String& glyph) : juce::Button (glyph) {}
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
};
} // namespace bru::ui
