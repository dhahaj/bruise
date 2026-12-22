#include "PluginEditor.h"
#include "Presets.h"
#include "gui/Lettering.h"
#include "gui/PedalArt.h"

using namespace bru;
using namespace bru::ui;

namespace
{
    constexpr float kW = (float) BruiseEditor::designWidth, kH = (float) BruiseEditor::designHeight;

    // Layout, in design units
    const juce::Rectangle<float> kStrip { 0.0f, 0.0f, kW, 60.0f };
    const juce::Rectangle<float> kBoard { 0.0f, 60.0f, kW, kH - 60.0f };
    const juce::Rectangle<float> kBody  { 150.0f, 184.0f, 340.0f, 572.0f };
    constexpr float kBodyCorner = 20.0f;

    constexpr float kKnobY = 292.0f, kKnobR = 27.0f;
    constexpr float kKnobX[3] = { 232.0f, 320.0f, 408.0f };
    const juce::Point<float> kToggle { 320.0f, 382.0f };
    constexpr float kToggleNut = 12.0f, kToggleReach = 95.0f;
    constexpr float kWordY = 426.0f, kWordCap = 52.0f;
    const juce::Point<float> kLed { 320.0f, 568.0f };
    constexpr float kLedBezel = 8.0f;
    const juce::Point<float> kSwitch { 320.0f, 662.0f };
    constexpr float kSwitchR = 30.0f;
    constexpr float kJackY = 338.0f;

    const juce::Colour kInk = colours::ink;
    const juce::Colour kShade { 0xff1a0d26 };   // the deep plum of the drop shades and keylines

    void ink (juce::Graphics& g, const juce::String& text, juce::Point<float> anchor, float cap, float weight,
              float tracking = 0.25f, type::Align align = type::Align::centre)
    {
        g.setColour (kInk);
        g.fillPath (type::lettering (text, anchor, cap, weight, tracking, align));
    }

    /** Small printing turned to run along a side wall, centred on 'centre'. 'up' reads bottom to top. */
    void inkAlongside (juce::Graphics& g, const juce::String& text, juce::Point<float> centre, float cap, bool up)
    {
        auto p = type::lettering (text, { 0.0f, -0.5f * cap }, cap, 0.16f, 0.4f);
        p.applyTransform (juce::AffineTransform::rotation (up ? -0.5f * juce::MathConstants<float>::pi
                                                              : 0.5f * juce::MathConstants<float>::pi)
                              .translated (centre));
        g.setColour (kInk);
        g.fillPath (p);
    }

    /** The name, sign-painter style: leaning capitals with a keyline and a drop shade. */
    void wordmark (juce::Graphics& g, const juce::String& text, juce::Point<float> anchor, float cap)
    {
        const float weight = 0.2f, tracking = 0.2f, slant = 0.2f;
        const auto letters = type::lettering (text, anchor, cap, weight, tracking, type::Align::centre, slant);

        g.setColour (kShade.withAlpha (0.9f));
        g.fillPath (letters, juce::AffineTransform::translation (0.06f * cap, 0.075f * cap));
        g.setColour (kShade);
        g.strokePath (letters, juce::PathStrokeType (0.055f * cap, juce::PathStrokeType::curved));
        g.setColour (kInk);
        g.fillPath (letters);

        // A twinkle off the last letter's shoulder.
        const float w = type::width (text, cap, tracking);
        const juce::Point<float> star (anchor.x + 0.5f * w + slant * cap + 0.16f * cap, anchor.y - 0.02f * cap);
        g.setColour (kShade);
        g.fillPath (type::sparkle (star.translated (0.04f * cap, 0.05f * cap), 0.2f * cap));
        g.setColour (kInk);
        g.fillPath (type::sparkle (star, 0.2f * cap));
    }

    /** Dots round a knob for 0 to 10, bigger at 0, 5 and 10. */
    void scale (juce::Graphics& g, juce::Point<float> c, float radius)
    {
        g.setColour (kInk);
        for (int i = 0; i <= 10; ++i)
        {
            const float a = knobStart + (knobEnd - knobStart) * (float) i / 10.0f;
            const float r = (i % 5 == 0) ? 1.6f : 1.0f;
            g.fillEllipse (art::circle (art::polar (c, a, radius), r));
        }
    }

    /** Rays round the LED, long and short in turn. */
    void sunburst (juce::Graphics& g, juce::Point<float> c, float inner, float outer)
    {
        g.setColour (kInk.withAlpha (0.85f));
        constexpr int rays = 24;
        for (int i = 0; i < rays; ++i)
        {
            const float a = (float) i * juce::MathConstants<float>::twoPi / (float) rays;
            const float r1 = i % 2 == 0 ? outer : inner + 0.55f * (outer - inner);
            g.drawLine ({ art::polar (c, a, inner), art::polar (c, a, r1) }, i % 2 == 0 ? 1.1f : 0.8f);
        }
        g.drawEllipse (art::circle (c, inner - 3.0f), 0.8f);
    }

    juce::Path cubic (juce::Point<float> a, juce::Point<float> b, juce::Point<float> c, juce::Point<float> d)
    {
        juce::Path p;
        p.startNewSubPath (a);
        p.cubicTo (b, c, d);
        return p;
    }
} // namespace

//==============================================================================
void BruiseEditor::Content::render (float ppu)
{
    renderedScale = ppu;
    const int W = juce::roundToInt (kW * ppu), H = juce::roundToInt (kH * ppu);
    background = juce::Image (juce::Image::RGB, W, H, true);
    juce::Graphics g (background);
    g.addTransform (juce::AffineTransform::scale (ppu));

    // ---- The board
    {
        auto carpet = art::boardCarpet (juce::roundToInt (kBoard.getWidth() * ppu), juce::roundToInt (kBoard.getHeight() * ppu), ppu, 7);
        g.drawImage (carpet, kBoard);
        juce::ColourGradient spot (juce::Colours::transparentBlack, kBody.getCentreX() - 40.0f, kBody.getCentreY() - 60.0f,
                                   juce::Colours::black.withAlpha (0.62f), kBody.getCentreX() + 480.0f, kBody.getCentreY(), true);
        spot.addColour (0.45, juce::Colours::black.withAlpha (0.2f));
        g.setGradientFill (spot);
        g.fillRect (kBoard);
    }

    // ---- Shadow, cables and plugs (under the enclosure's edge)
    art::enclosureShadow (g, kBody, kBodyCorner);
    {
        const juce::Point<float> inJack (kBody.getRight(), kJackY), outJack (kBody.getX(), kJackY);
        const juce::Point<float> dcJack (kBody.getCentreX(), kBody.getY());
        const auto inEnd = inJack + juce::Point<float> (2.92f * 26.0f, 0.0f);
        const auto outEnd = outJack - juce::Point<float> (2.92f * 26.0f, 0.0f);
        const auto dcEnd = dcJack - juce::Point<float> (0.0f, 1.72f * 22.0f);

        art::cable (g, cubic (inEnd, inEnd.translated (46.0f, 0.0f), { 610.0f, 600.0f }, { 690.0f, 790.0f }), 12.0f);
        art::cable (g, cubic (outEnd, outEnd.translated (-40.0f, 0.0f), { 20.0f, 640.0f }, { -50.0f, 840.0f }), 12.0f);
        art::cable (g, cubic (dcEnd, dcEnd.translated (0.0f, -36.0f), { 470.0f, 110.0f }, { 520.0f, 40.0f }), 7.0f);

        art::jackPlug (g, inJack, { 1.0f, 0.0f }, 26.0f);
        art::jackPlug (g, outJack, { -1.0f, 0.0f }, 26.0f);
        art::dcPlug (g, dcJack, { 0.0f, -1.0f }, 22.0f);
        art::jackNut (g, inJack, { 1.0f, 0.0f }, 26.0f);
        art::jackNut (g, outJack, { -1.0f, 0.0f }, 26.0f);
        art::jackNut (g, dcJack, { 0.0f, -1.0f }, 20.0f);
    }

    // ---- The enclosure
    const auto face = kBody.reduced (10.0f);
    auto paint = art::flakePaint (juce::roundToInt (face.getWidth() * ppu), juce::roundToInt (face.getHeight() * ppu), ppu, 1912,
                                  { 0.3f, 0.2f });
    const auto top = art::enclosure (g, kBody, kBodyCorner, paint);

    // ---- Printing
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (top);

        // A pinstripe round the face
        g.setColour (kInk.withAlpha (0.7f));
        g.drawRoundedRectangle (face.reduced (9.0f), 9.0f, 1.0f);

        // Knob names and scales
        const char* names[3] = { "GAIN", "TONE", "LEVEL" };
        for (int i = 0; i < 3; ++i)
        {
            ink (g, names[i], { kKnobX[i], kKnobY - kKnobR - 27.0f }, 8.5f, 0.16f, 0.32f);
            scale (g, { kKnobX[i], kKnobY }, kKnobR + 9.0f);
        }

        // The mode toggle's two positions
        ink (g, "STANDARD", { kToggle.x - 37.0f, kToggle.y - 3.5f }, 7.0f, 0.16f, 0.3f, type::Align::right);
        ink (g, "CUSTOM", { kToggle.x + 37.0f, kToggle.y - 3.5f }, 7.0f, 0.16f, 0.3f, type::Align::left);

        // Name and kind
        wordmark (g, "BRUISE", { kW * 0.5f, kWordY }, kWordCap);
        {
            const juce::String kind ("BLUES OVERDRIVE");
            const float cap = 8.0f, tracking = 0.5f, y = kWordY + kWordCap + 20.0f;
            ink (g, kind, { kW * 0.5f, y }, cap, 0.15f, tracking);
            const float half = 0.5f * type::width (kind, cap, tracking) + 12.0f;
            g.setColour (kInk);
            g.fillPath (type::sparkle ({ kW * 0.5f - half, y + 0.5f * cap }, 5.0f));
            g.fillPath (type::sparkle ({ kW * 0.5f + half, y + 0.5f * cap }, 5.0f));
        }

        // The jacks
        inkAlongside (g, "INPUT", { face.getRight() - 13.0f, kJackY }, 6.5f, false);
        inkAlongside (g, "OUTPUT", { face.getX() + 13.0f, kJackY }, 6.5f, true);
        ink (g, "9V", { kBody.getCentreX(), face.getY() + 13.0f }, 6.5f, 0.16f, 0.3f);

        // Rays round the LED
        sunburst (g, kLed, kLedBezel + 7.0f, kLedBezel + 17.0f);

        ink (g, "STRAY VOLTAGE", { kW * 0.5f, face.getBottom() - 25.0f }, 6.0f, 0.16f, 0.6f);

        // Shadows of the parts that sit on the panel
        for (float x : kKnobX)
            art::knobShadow (g, { x, kKnobY }, kKnobR);

        // The gloss over all of it
        art::clearCoat (g, face);
    }

    // ---- The strip
    {
        juce::ColourGradient sg (juce::Colour (0xff221f27), 0.0f, 0.0f, juce::Colour (0xff0f0e12), 0.0f, kStrip.getBottom(), false);
        g.setGradientFill (sg);
        g.fillRect (kStrip);
        juce::ColourGradient fall (juce::Colours::black.withAlpha (0.55f), 0.0f, kStrip.getBottom(),
                                   juce::Colours::transparentBlack, 0.0f, kStrip.getBottom() + 18.0f, false);
        g.setGradientFill (fall);
        g.fillRect (kStrip.withY (kStrip.getBottom()).withHeight (18.0f));
        g.setColour (colours::accent.withAlpha (0.45f));
        g.fillRect (kStrip.withTop (kStrip.getBottom() - 1.0f));
    }
}

void BruiseEditor::Content::paint (juce::Graphics& g)
{
    // Render for the real pixel density, so the cached artwork stays sharp at any window size or
    // screen scale. While the window is being resized, stretch the last render and redo it once
    // the size settles.
    const float density = juce::jlimit (0.5f, 6.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const bool stale = ! background.isValid() || std::abs (density - renderedScale) > 0.005f * renderedScale;
    if (stale && (! background.isValid() || renderNow))
        render (density);
    else if (stale)
        startTimer (200);
    renderNow = false;

    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
    g.drawImage (background, getLocalBounds().toFloat());
}

void BruiseEditor::Content::timerCallback()
{
    stopTimer();
    renderNow = true;
    repaint();
}

//==============================================================================
BruiseEditor::BruiseEditor (BruiseProcessor& p)
    : AudioProcessorEditor (&p),
      proc (p),
      inTrim (p.apvts, pid::inTrim, "IN TRIM"),
      outTrim (p.apvts, pid::outTrim, "OUT TRIM"),
      hq (p.apvts, pid::hq, "HQ"),
      gain (p.apvts, pid::gain, kKnobR),
      tone (p.apvts, pid::tone, kKnobR),
      level (p.apvts, pid::level, kKnobR),
      mode (p.apvts, pid::mode, kToggleNut),
      footswitch (p.apvts, pid::bypass),
      led (kLedBezel)
{
    addAndMakeVisible (content);

    // Utility strip
    for (auto* c : std::initializer_list<juce::Component*> { &prevPreset, &presetBox, &nextPreset, &inTrim, &inMeter, &outTrim, &hq })
        content.addAndMakeVisible (c);
    const auto& presets = factoryPresets();
    for (int i = 0; i < (int) presets.size(); ++i)
        presetBox.addItem (presets[(size_t) i].name, i + 1);
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx != proc.getCurrentProgram())
            proc.setCurrentProgram (idx);
        if (idx >= 0)
            presetBox.setTooltip (factoryPresets()[(size_t) idx].blurb);
    };
    prevPreset.onClick = [this]
    {
        const int n = proc.getNumPrograms();
        proc.setCurrentProgram ((proc.getCurrentProgram() + n - 1) % n);
    };
    nextPreset.onClick = [this]
    {
        proc.setCurrentProgram ((proc.getCurrentProgram() + 1) % proc.getNumPrograms());
    };
    prevPreset.setTooltip ("Previous preset");
    nextPreset.setTooltip ("Next preset");
    inTrim.setTooltip ("Input trim: matches your DI level to the pedal. 0 dBFS is a 2 V peak at the input jack, like a hot humbucker.");
    inMeter.setTooltip ("Level arriving at the pedal's input jack, in dBFS.");
    outTrim.setTooltip ("Output trim: a plain digital level after the pedal.");
    hq.setTooltip ("HQ: doubles the oversampling. For mixing and rendering; costs about twice the CPU.");

    // The pedal
    for (auto* c : std::initializer_list<juce::Component*> { &gain, &tone, &level, &mode, &led, &footswitch })
        content.addAndMakeVisible (c);
    gain.setTooltip ("Gain: one dual-gang pot sets both gain stages at once. Even at zero there is a little hair; "
                     "past noon the diodes and the op-amps' own limits take over.");
    tone.setTooltip ("Tone: after the clipping. Up for bite and sparkle, down for a rounder, darker voice.");
    level.setTooltip ("Level: the output volume. Unity is around 3 with the gain low and nearer 2 with it high, depending on how hot your guitar is.");
    mode.setTooltip ("Mode: Standard is the original circuit. Custom keeps the bass tighter going into the clipping, "
                     "thickens the low mids and smooths the top.");
    footswitch.setTooltip ("Footswitch: effect on or off. Off is a click-free bypass, delayed to line up with the effect.");

    setLookAndFeel (&lnf);

    // Window: read the saved size first, because setting the limits already triggers resized().
    const double scale = juce::jlimit (0.5, 2.0, (double) p.apvts.state.getProperty ("uiScale", defaultScale));
    setResizable (true, true);
    setResizeLimits (designWidth / 2, designHeight / 2, designWidth * 2, designHeight * 2);
    getConstrainer()->setFixedAspectRatio ((double) designWidth / designHeight);
    setSize (juce::roundToInt (designWidth * scale), juce::roundToInt (designHeight * scale));
    constructed = true;

    refreshPresetBox();
    timerCallback();
    startTimerHz (30);
}

BruiseEditor::~BruiseEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void BruiseEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::strip);
}

void BruiseEditor::resized()
{
    const float scale = (float) getWidth() / (float) designWidth;
    content.setBounds (0, 0, designWidth, designHeight);
    content.setTransform (juce::AffineTransform::scale (scale));
    if (constructed)
        proc.apvts.state.setProperty ("uiScale", scale, nullptr);

    // Utility strip
    prevPreset.setBounds (14, 15, 28, 30);
    presetBox.setBounds (46, 15, 210, 30);
    nextPreset.setBounds (260, 15, 28, 30);
    inTrim.setBounds (306, 10, 104, 40);
    inMeter.setBounds (412, 12, 8, 36);
    outTrim.setBounds (436, 10, 104, 40);
    hq.setBounds (552, 16, 74, 28);

    // The pedal
    PedalKnob* knobs[3] = { &gain, &tone, &level };
    for (int i = 0; i < 3; ++i)
        knobs[i]->setBounds (juce::roundToInt (kKnobX[i] - 44.0f), juce::roundToInt (kKnobY - 1.2f * kKnobR),
                             88, juce::roundToInt (2.7f * kKnobR + 24.0f));
    mode.setBounds (juce::roundToInt (kToggle.x - kToggleReach), juce::roundToInt (kToggle.y - 24.0f),
                    juce::roundToInt (2.0f * kToggleReach), 48);
    const int sw = juce::roundToInt (2.0f * (kSwitchR + 7.0f));
    footswitch.setBounds (juce::roundToInt (kSwitch.x) - sw / 2, juce::roundToInt (kSwitch.y) - sw / 2, sw, sw);
    const int lw = juce::roundToInt (2.0f * 6.6f * kLedBezel);
    led.setBounds (juce::roundToInt (kLed.x) - lw / 2, juce::roundToInt (kLed.y) - lw / 2, lw, lw);
}

void BruiseEditor::refreshPresetBox()
{
    const int prog = proc.getCurrentProgram();
    if (prog != lastProgram)
    {
        lastProgram = prog;
        presetBox.setSelectedId (prog + 1, juce::dontSendNotification);
        presetBox.setTooltip (factoryPresets()[(size_t) juce::jlimit (0, (int) factoryPresets().size() - 1, prog)].blurb);
    }
}

void BruiseEditor::timerCallback()
{
    auto& m = proc.getEngine().meters;
    refreshPresetBox();
    inMeter.push (m.inPeak.exchange (0.0f));
    m.outPeak.exchange (0.0f);
    m.diodePeak.exchange (0.0f);

    const bool bypassed = proc.apvts.getRawParameterValue (pid::bypass)->load() > 0.5f;
    led.setLit (bypassed ? 0.0f : 1.0f);
}
