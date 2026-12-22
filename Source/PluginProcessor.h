#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"
#include "dsp/Engine.h"

class BruiseProcessor : public juce::AudioProcessor,
                        private juce::AsyncUpdater
{
public:
    BruiseProcessor();
    ~BruiseProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Bruise"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram.load(); }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    juce::AudioProcessorValueTreeState apvts;
    bru::Engine& getEngine() noexcept { return engine; }

    /** Reset every parameter (except HQ and the footswitch) to its default value. */
    void resetAllToDefaults();

private:
    void handleAsyncUpdate() override;
    void readParameters (bru::EngineParams& p) const noexcept;
    void run (juce::AudioBuffer<float>& buffer, bool forceBypass) noexcept;

    struct Raw;
    std::unique_ptr<Raw> raw;

    bru::Engine engine;
    bru::EngineParams params;
    std::atomic<int> currentProgram { 0 };
    std::atomic<int> reportedLatency { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BruiseProcessor)
};
