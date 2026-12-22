#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** The pedal's printing: Stray Voltage's monoline capital alphabet, built from strokes so the
    artwork looks the same on every system and owes nothing to anyone's typeface. */
namespace bru::ui::type
{
/** Where a line of lettering sits relative to the point it is placed at. */
enum class Align { left, centre, right };

/** Centrelines of a string, cap height 1 at the origin's baseline-top, in letter units.
    'tracking' is the extra space between letters, in cap heights. Returns the advance width. */
float centrelines (juce::Path& out, const juce::String& text, float tracking);

/** Lettering ready to fill: centrelines stroked with 'weight' (in cap heights) and scaled to
    'cap' pixels. 'anchor' is the top of the capitals, at the left, centre or right edge.
    'slant' leans the capitals to the right by that fraction of the cap height. */
juce::Path lettering (const juce::String& text, juce::Point<float> anchor, float cap, float weight,
                      float tracking = 0.18f, Align align = Align::centre, float slant = 0.0f);

/** Width a line of lettering will take, in pixels. */
float width (const juce::String& text, float cap, float tracking = 0.18f);

/** A four-pointed sparkle (the atomic-age kind), 'radius' to the long points. */
juce::Path sparkle (juce::Point<float> centre, float radius);
} // namespace bru::ui::type
