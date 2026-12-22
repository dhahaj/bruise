#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

using namespace bru;

/** Cached raw parameter pointers, read lock-free on the audio thread. */
struct BruiseProcessor::Raw
{
    explicit Raw (juce::AudioProcessorValueTreeState& s)
    {
        auto get = [&s] (const char* id)
        {
            auto* p = s.getRawParameterValue (id);
            jassert (p != nullptr);
            return p;
        };

        gain = get (pid::gain); tone = get (pid::tone); level = get (pid::level); mode = get (pid::mode);
        inTrim = get (pid::inTrim); outTrim = get (pid::outTrim); hq = get (pid::hq); bypass = get (pid::bypass);
    }

    using P = std::atomic<float>*;
    P gain, tone, level, mode, inTrim, outTrim, hq, bypass;
};

//==============================================================================
BruiseProcessor::BruiseProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "BRUISE", createParameterLayout())
{
    raw = std::make_unique<Raw> (apvts);
}

BruiseProcessor::~BruiseProcessor()
{
    cancelPendingUpdate();
}

//==============================================================================
void BruiseProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    readParameters (params);
    engine.prepare (sampleRate, std::max (16, samplesPerBlock), params.quality);
    const int lat = engine.getLatencySamples();
    reportedLatency.store (lat);
    setLatencySamples (lat);
}

void BruiseProcessor::releaseResources() {}

void BruiseProcessor::reset()
{
    engine.reset();
}

bool BruiseProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();

    if (out != mono && out != stereo) return false;
    if (in != mono && in != stereo)   return false;
    return ! (in == stereo && out == mono);   // mono->mono, mono->stereo, stereo->stereo
}

juce::AudioProcessorParameter* BruiseProcessor::getBypassParameter() const
{
    return apvts.getParameter (pid::bypass);
}

void BruiseProcessor::readParameters (EngineParams& p) const noexcept
{
    const auto& r = *raw;
    auto f = [] (std::atomic<float>* a) { return (double) a->load (std::memory_order_relaxed); };
    auto b = [] (std::atomic<float>* a) { return a->load (std::memory_order_relaxed) >= 0.5f; };

    p.gain = f (r.gain) / 10.0;
    p.tone = f (r.tone) / 10.0;
    p.level = f (r.level) / 10.0;
    p.custom = b (r.mode);   // the choice's index: 0 Standard, 1 Custom
    p.inTrimDb = f (r.inTrim);
    p.outTrimDb = f (r.outTrim);
    p.quality = b (r.hq) ? Quality::ultra : Quality::high;   // HQ doubles the desktop rate
    p.bypass = b (r.bypass);
}

void BruiseProcessor::run (juce::AudioBuffer<float>& buffer, bool forceBypass) noexcept
{
    const int numIn  = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    const int n = buffer.getNumSamples();
    if (n == 0 || numOut == 0)
        return;

    readParameters (params);
    if (forceBypass)
        params.bypass = true;

    engine.process (buffer.getArrayOfWritePointers(), std::min (2, numIn), std::min (2, numOut), n, params);

    for (int c = 2; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);

    if (engine.getLatencySamples() != reportedLatency.load())
        triggerAsyncUpdate();
}

void BruiseProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    run (buffer, false);
}

void BruiseProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // Hosts that bypass without our parameter still get the latency-aligned dry signal.
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    run (buffer, true);
}

void BruiseProcessor::handleAsyncUpdate()
{
    const int lat = engine.getLatencySamples();
    reportedLatency.store (lat);
    setLatencySamples (lat);
}

//==============================================================================
juce::AudioProcessorEditor* BruiseProcessor::createEditor()
{
    return new BruiseEditor (*this);
}

//==============================================================================
int BruiseProcessor::getNumPrograms()
{
    return (int) factoryPresets().size();
}

const juce::String BruiseProcessor::getProgramName (int index)
{
    const auto& list = factoryPresets();
    return juce::isPositiveAndBelow (index, (int) list.size()) ? juce::String (list[(size_t) index].name) : juce::String();
}

void BruiseProcessor::resetAllToDefaults()
{
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->getParameterID() != pid::hq && rp->getParameterID() != pid::bypass)
                rp->setValueNotifyingHost (rp->getDefaultValue());
}

void BruiseProcessor::setCurrentProgram (int index)
{
    const auto& list = factoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) list.size()))
        return;

    currentProgram.store (index);
    resetAllToDefaults();

    for (const auto& [id, value] : list[(size_t) index].values)
        if (auto* p = apvts.getParameter (id))
            p->setValueNotifyingHost (p->convertTo0to1 (value));
}

void BruiseProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram.load(), nullptr);
    state.setProperty ("pluginVersion", BRUISE_VERSION, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void BruiseProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            currentProgram.store (juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0)));
            apvts.replaceState (tree);
        }
}

//==============================================================================
#if ! BRUISE_TESTS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new BruiseProcessor();
}
#endif
