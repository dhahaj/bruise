#include "Widgets.h"
#include "Lettering.h"
#include "PedalArt.h"

namespace bru::ui
{
namespace
{
    void fillLettering (juce::Graphics& g, const juce::String& text, juce::Point<float> anchor, float cap, float weight,
                        juce::Colour colour, float tracking = 0.22f, type::Align align = type::Align::centre)
    {
        g.setColour (colour);
        g.fillPath (type::lettering (text, anchor, cap, weight, tracking, align));
    }
} // namespace

//==============================================================================
PedalKnob::PedalKnob (APVTS& state, const juce::String& paramID, float knobRadius)
    : radius (knobRadius)
{
    setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setRotaryParameters (knobStart, knobEnd, true);
    setMouseDragSensitivity (260);
    setVelocityModeParameters (0.8, 1, 0.08, false, juce::ModifierKeys::shiftModifier);
    attachment = std::make_unique<APVTS::SliderAttachment> (state, paramID, *this);
    if (auto* p = state.getParameter (paramID))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
}

juce::Point<float> PedalKnob::centre() const noexcept
{
    return { (float) getWidth() * 0.5f, radius * 1.2f };
}

void PedalKnob::paint (juce::Graphics& g)
{
    const float pos = (float) valueToProportionOfLength (getValue());
    const float angle = knobStart + pos * (knobEnd - knobStart);
    const bool active = hover || isMouseButtonDown();
    art::knob (g, centre(), radius, angle, active);

    if (active)
    {
        const auto text = getTextFromValue (getValue());
        const float cap = 8.0f;
        const float w = type::width (text, cap, 0.2f) + 14.0f;
        const auto c = centre();
        const juce::Rectangle<float> tag (c.x - 0.5f * w, c.y + radius + 0.5f * radius, w, cap + 9.0f);
        g.setColour (juce::Colour (0xe0141210));
        g.fillRoundedRectangle (tag, 4.0f);
        g.setColour (colours::accent.withAlpha (0.7f));
        g.drawRoundedRectangle (tag.reduced (0.5f), 4.0f, 0.8f);
        fillLettering (g, text, { tag.getCentreX(), tag.getY() + 4.5f }, cap, 0.14f, colours::cream, 0.2f);
    }
}

bool PedalKnob::hitTest (int x, int y)
{
    return centre().getDistanceFrom ({ (float) x, (float) y }) <= radius * 1.08f;
}

void PedalKnob::mouseEnter (const juce::MouseEvent& e) { hover = true; juce::Slider::mouseEnter (e); repaint(); }
void PedalKnob::mouseExit (const juce::MouseEvent& e)  { hover = false; juce::Slider::mouseExit (e); repaint(); }
void PedalKnob::mouseUp (const juce::MouseEvent& e)
{
    juce::Slider::mouseUp (e);
    hover = isMouseOver();
    repaint();
}

//==============================================================================
Footswitch::Footswitch (APVTS& state, const juce::String& bypassID)
    : juce::Button ("Footswitch")
{
    setClickingTogglesState (true);
    attachment = std::make_unique<APVTS::ButtonAttachment> (state, bypassID, *this);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void Footswitch::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto b = getLocalBounds().toFloat();
    art::footswitch (g, b.getCentre(), juce::jmin (b.getWidth(), b.getHeight()) * 0.5f - 7.0f, down, highlighted);
}

bool Footswitch::hitTest (int x, int y)
{
    const auto b = getLocalBounds().toFloat();
    return b.getCentre().getDistanceFrom ({ (float) x, (float) y }) <= juce::jmin (b.getWidth(), b.getHeight()) * 0.5f - 4.0f;
}

//==============================================================================
void PedalLed::setLit (float amount)
{
    amount = juce::jlimit (0.0f, 1.0f, amount);
    if (std::abs (amount - lit) > 0.002f)
    {
        lit = amount;
        repaint();
    }
}

void PedalLed::paint (juce::Graphics& g)
{
    const auto c = getLocalBounds().toFloat().getCentre();
    art::ledGlow (g, c, bezel, lit);
    art::led (g, c, bezel, lit);
}

//==============================================================================
ModeToggle::ModeToggle (APVTS& state, const juce::String& paramID, float nutRadius)
    : nut (nutRadius),
      attachment (*state.getParameter (paramID), [this] (float v)
                  {
                      const bool c = v >= 0.5f;
                      if (c != custom)
                      {
                          custom = c;
                          repaint();
                      }
                  }, nullptr)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    attachment.sendInitialUpdate();
}

void ModeToggle::paint (juce::Graphics& g)
{
    art::toggle (g, getLocalBounds().toFloat().getCentre(), nut, custom, hover);
}

void ModeToggle::mouseDown (const juce::MouseEvent& e)
{
    // A click on the switch throws it the other way; a click out on a printed name picks that side.
    const float dx = e.position.x - (float) getWidth() * 0.5f;
    const bool wantCustom = std::abs (dx) <= 1.2f * nut ? ! custom : dx > 0.0f;
    attachment.setValueAsCompleteGesture (wantCustom ? 1.0f : 0.0f);
}

//==============================================================================
TrimKnob::TrimKnob (APVTS& state, const juce::String& paramID, const juce::String& cap)
    : caption (cap)
{
    setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setRotaryParameters (knobStart, knobEnd, true);
    setMouseDragSensitivity (220);
    setVelocityModeParameters (0.8, 1, 0.08, false, juce::ModifierKeys::shiftModifier);
    attachment = std::make_unique<APVTS::SliderAttachment> (state, paramID, *this);
    if (auto* p = state.getParameter (paramID))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
}

void TrimKnob::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float r = juce::jmin (b.getHeight() * 0.5f - 2.0f, b.getWidth() * 0.22f);
    const juce::Point<float> c (b.getX() + r + 3.0f, b.getCentreY());
    const float pos = (float) valueToProportionOfLength (getValue());
    art::trimKnob (g, c, r, knobStart + pos * (knobEnd - knobStart), hover || isMouseButtonDown());

    const float tx = c.x + r + 7.0f;
    fillLettering (g, caption, { tx, b.getCentreY() - 10.0f }, 7.0f, 0.15f, colours::creamDim, 0.25f, type::Align::left);
    fillLettering (g, getTextFromValue (getValue()), { tx, b.getCentreY() + 2.5f }, 7.5f, 0.15f,
                   hover || isMouseButtonDown() ? colours::cream : colours::accent, 0.18f, type::Align::left);
}

//==============================================================================
void LedMeter::push (float peak)
{
    const float db = peak > 1.0e-6f ? 20.0f * std::log10 (peak) : -120.0f;
    level = db > level ? db : juce::jmax (db, level - 1.6f);
    if (db >= hold)
    {
        hold = db;
        holdTicks = 40;
    }
    else if (--holdTicks <= 0)
    {
        hold = juce::jmax (level, hold - 1.0f);
    }
    repaint();
}

void LedMeter::paint (juce::Graphics& g)
{
    static constexpr float marks[] = { -30.0f, -24.0f, -18.0f, -12.0f, -9.0f, -6.0f, -3.0f, 0.0f };
    constexpr int n = (int) std::size (marks);
    const auto b = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff070708));
    g.fillRoundedRectangle (b, 2.0f);
    const float gap = 1.5f, segH = (b.getHeight() - gap * (float) (n + 1)) / (float) n;
    for (int i = 0; i < n; ++i)
    {
        const auto col = marks[i] >= 0.0f ? colours::meterHigh : marks[i] >= -6.0f ? colours::meterMid : colours::meterLow;
        const bool on = level >= marks[i] || (hold >= marks[i] && hold < (i + 1 < n ? marks[i + 1] : 1.0e9f));
        const juce::Rectangle<float> seg (b.getX() + 1.5f, b.getBottom() - gap - (float) (i + 1) * (segH + gap), b.getWidth() - 3.0f, segH);
        g.setColour (on ? col : col.withAlpha (0.13f));
        g.fillRoundedRectangle (seg, 1.0f);
    }
}

//==============================================================================
StripToggle::StripToggle (APVTS& state, const juce::String& paramID, const juce::String& label)
    : juce::Button (label)
{
    setClickingTogglesState (true);
    attachment = std::make_unique<APVTS::ButtonAttachment> (state, paramID, *this);
}

void StripToggle::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto b = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    g.setColour (down ? colours::strip : colours::stripHi);
    g.fillRoundedRectangle (b, 4.0f);
    g.setColour ((highlighted ? colours::accent : colours::accentDim).withAlpha (0.9f));
    g.drawRoundedRectangle (b, 4.0f, 1.0f);

    const juce::Point<float> lamp (b.getX() + 11.0f, b.getCentreY());
    if (on)
    {
        g.setColour (colours::accent.withAlpha (0.35f));
        g.fillEllipse (art::circle (lamp, 6.0f));
    }
    g.setColour (on ? juce::Colour (0xffd9c6ff) : juce::Colour (0xff2e2838));
    g.fillEllipse (art::circle (lamp, 3.2f));
    fillLettering (g, getButtonText(), { b.getX() + 20.0f, b.getCentreY() - 4.0f }, 8.0f, 0.15f,
                   on ? colours::cream : colours::creamDim, 0.25f, type::Align::left);
}

//==============================================================================
void StripButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto b = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (down ? colours::strip : colours::stripHi);
    g.fillRoundedRectangle (b, 4.0f);
    g.setColour ((highlighted ? colours::accent : colours::accentDim).withAlpha (0.9f));
    g.drawRoundedRectangle (b, 4.0f, 1.0f);

    const auto c = b.getCentre();
    const float s = juce::jmin (b.getWidth(), b.getHeight()) * 0.2f;
    const bool left = getButtonText() == "<";
    juce::Path tri;
    tri.addTriangle (c.x + (left ? -s : s), c.y, c.x + (left ? s : -s) * 0.8f, c.y - s, c.x + (left ? s : -s) * 0.8f, c.y + s);
    g.setColour (highlighted ? colours::cream : colours::accent);
    g.fillPath (tri);
}
} // namespace bru::ui
