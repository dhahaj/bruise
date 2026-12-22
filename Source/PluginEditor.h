#pragma once

#include "PluginProcessor.h"
#include "gui/LookAndFeel.h"
#include "gui/Widgets.h"

class BruiseEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit BruiseEditor (BruiseProcessor&);
    ~BruiseEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int designWidth = 640;
    static constexpr int designHeight = 860;
    static constexpr double defaultScale = 0.8;

private:
    void timerCallback() override;
    void refreshPresetBox();

    /** The pedal on its board: laid out at the design size, then scaled as a whole. The board,
        cables, enclosure and printing are rendered once for the screen's pixel density and kept. */
    struct Content : public juce::Component, private juce::Timer
    {
        void paint (juce::Graphics&) override;

    private:
        void render (float pixelsPerUnit);
        void timerCallback() override;

        juce::Image background;
        float renderedScale = 0.0f;
        bool renderNow = false;
    };

    BruiseProcessor& proc;
    bru::ui::BruiseLookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 700 };
    Content content;

    // Utility strip
    bru::ui::StripButton prevPreset { "<" }, nextPreset { ">" };
    juce::ComboBox presetBox;
    bru::ui::TrimKnob inTrim, outTrim;
    bru::ui::LedMeter inMeter;
    bru::ui::StripToggle hq;

    // The pedal
    bru::ui::PedalKnob gain, tone, level;
    bru::ui::ModeToggle mode;
    bru::ui::Footswitch footswitch;
    bru::ui::PedalLed led;

    bool constructed = false;
    int lastProgram = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BruiseEditor)
};
