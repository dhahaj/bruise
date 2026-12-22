#include "LookAndFeel.h"
#include "Widgets.h"

namespace bru::ui
{
juce::Font font (float height, bool bold)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

BruiseLookAndFeel::BruiseLookAndFeel()
{
    setColour (juce::ComboBox::textColourId, colours::cream);
    setColour (juce::ComboBox::backgroundColourId, colours::strip);
    setColour (juce::ComboBox::outlineColourId, colours::accentDim);
    setColour (juce::ComboBox::arrowColourId, colours::accent);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff17151b));
    setColour (juce::PopupMenu::textColourId, colours::cream);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::accent.withAlpha (0.85f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colour (0xff141210));
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0141217));
    setColour (juce::TooltipWindow::textColourId, colours::cream);
    setColour (juce::TooltipWindow::outlineColourId, colours::accentDim);
}

void BruiseLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool down, int, int, int, int, juce::ComboBox& box)
{
    const auto b = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.5f);
    g.setColour (down ? colours::strip : juce::Colour (0xff1c1a21));
    g.fillRoundedRectangle (b, 4.0f);
    g.setColour ((box.isMouseOver (true) ? colours::accent : colours::accentDim).withAlpha (0.95f));
    g.drawRoundedRectangle (b, 4.0f, 1.0f);

    const float ax = (float) w - 16.0f, ay = (float) h * 0.5f;
    juce::Path arrow;
    arrow.addTriangle (ax - 4.5f, ay - 2.5f, ax + 4.5f, ay - 2.5f, ax, ay + 3.0f);
    g.setColour (colours::accent);
    g.fillPath (arrow);
}

juce::Font BruiseLookAndFeel::getComboBoxFont (juce::ComboBox&) { return font (14.5f); }

void BruiseLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (8, 1, box.getWidth() - 30, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

juce::Font BruiseLookAndFeel::getPopupMenuFont() { return font (15.0f); }

void BruiseLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
    g.setColour (colours::accentDim);
    g.drawRect (0, 0, w, h, 1);
}

void BruiseLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h)
{
    const auto b = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (b, 4.0f);
    g.setColour (findColour (juce::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.0f);

    juce::AttributedString s;
    s.setJustification (juce::Justification::centredLeft);
    s.append (text, font (13.5f), findColour (juce::TooltipWindow::textColourId));
    juce::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths (s, 320.0f);
    layout.draw (g, b.reduced (9.0f, 6.0f));
}

juce::Rectangle<int> BruiseLookAndFeel::getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent)
{
    juce::AttributedString s;
    s.append (text, font (13.5f));
    juce::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths (s, 320.0f);
    const int w = (int) std::ceil (layout.getWidth()) + 18, h = (int) std::ceil (layout.getHeight()) + 12;
    return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                 pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h)
        .constrainedWithin (parent);
}

void BruiseLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging)
{
    g.setColour (colours::accent.withAlpha (over || dragging ? 0.8f : 0.35f));
    for (int i = 1; i <= 3; ++i)
    {
        const float d = (float) i * 4.0f;
        g.drawLine ((float) w - d, (float) h - 1.0f, (float) w - 1.0f, (float) h - d, 1.0f);
    }
}
} // namespace bru::ui
