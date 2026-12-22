#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bru::ui
{
/** System font at a given height, used where text is arbitrary (preset names, menus, tooltips). */
juce::Font font (float height, bool bold = false);

/** Dark strip with lilac trim for the preset menu, its popup and tooltips. */
class BruiseLookAndFeel : public juce::LookAndFeel_V4
{
public:
    BruiseLookAndFeel();

    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int w, int h) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parentArea) override;
    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};
} // namespace bru::ui
