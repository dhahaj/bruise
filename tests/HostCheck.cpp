// Loads the built Bruise.vst3 through JUCE's VST3 hosting code, the same route a DAW takes,
// and checks the things hosts care about: it scans, instantiates, reports latency and programs,
// processes audio under automation, restores state, survives sample-rate changes and opens its editor.
//
//   BruiseHostCheck path/to/Bruise.vst3
//
// Exit code = number of failed checks.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <iostream>
#include <cmath>

namespace
{
int failures = 0, passes = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    (ok ? passes : failures)++;
}

double toDb (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

/** Runs `seconds` of a test tone through the instance; returns the output peak or -1 if anything was not finite. */
double run (juce::AudioPluginInstance& p, double sr, int block, double seconds, juce::Random* automation)
{
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    auto params = p.getParameters();
    double peak = 0.0;
    int64_t n = 0;
    const auto total = (int64_t) (seconds * sr);

    for (int64_t done = 0; done < total; done += block)
    {
        if (automation != nullptr)
            for (int k = 0; k < 3; ++k)
            {
                auto* param = params[automation->nextInt (params.size())];
                const auto name = param->getName (64);
                if (! name.containsIgnoreCase ("HQ") && ! name.containsIgnoreCase ("Bypass") && ! name.containsIgnoreCase ("Program"))
                    param->setValueNotifyingHost (automation->nextFloat());
            }

        for (int i = 0; i < block; ++i, ++n)
        {
            const double t = (double) n / sr;
            const float x = (float) (0.2 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t)
                                     + 0.05 * std::sin (juce::MathConstants<double>::twoPi * 3300.0 * t));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float y = buffer.getSample (c, i);
                if (! std::isfinite (y))
                    return -1.0;
                peak = std::max (peak, (double) std::abs (y));
            }
    }
    return peak;
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 2)
    {
        std::cerr << "usage: BruiseHostCheck path/to/Bruise.vst3" << std::endl;
        return 2;
    }

    const juce::String path = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]).getFullPathName();
    std::cout << "Hosting " << path << std::endl << std::endl;

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, path);
    check (types.size() == 1, "the bundle scans as exactly one plug-in");
    if (types.isEmpty())
        return failures;

    const auto& desc = *types[0];
    std::cout << "  " << desc.name << " by " << desc.manufacturerName << ", version " << desc.version
              << ", category " << desc.category << ", " << desc.numInputChannels << " in / " << desc.numOutputChannels << " out" << std::endl;
    check (desc.name == "Bruise" && ! desc.isInstrument, "name and type are right");

    juce::String error;
    auto plugin = format.createInstanceFromDescription (desc, 48000.0, 512, error);
    check (plugin != nullptr, "instantiates" + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));
    if (plugin == nullptr)
        return failures;

    plugin->prepareToPlay (48000.0, 512);
    const int latency = plugin->getLatencySamples();
    check (latency > 0 && latency < 2048, "reports " + juce::String (latency) + " samples of latency to the host");
    check (plugin->getParameters().size() >= 8, juce::String (plugin->getParameters().size()) + " host-visible parameters");
    check (plugin->getNumPrograms() >= 12, juce::String (plugin->getNumPrograms()) + " programs, e.g. \"" + plugin->getProgramName (5) + "\"");
    check (plugin->getBypassParameter() != nullptr, "exposes a host bypass parameter");

    // Audio with and without automation
    {
        const double clean = run (*plugin, 48000.0, 512, 3.0, nullptr);
        check (clean >= 0.0 && clean < 1.0, "default settings process cleanly (peak " + juce::String (toDb (clean), 1) + " dBFS)");

        juce::Random rng (11);
        const double automated = run (*plugin, 48000.0, 512, 10.0, &rng);
        check (automated >= 0.0, "10 s of host automation stays finite (peak " + juce::String (toDb (automated), 1) + " dBFS)");
    }

    // Programs and state
    {
        plugin->setCurrentProgram (5);
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        check (state.getSize() > 100, "saves state (" + juce::String ((int) state.getSize()) + " bytes)");

        auto second = format.createInstanceFromDescription (desc, 48000.0, 512, error);
        if (second != nullptr)
        {
            second->setStateInformation (state.getData(), (int) state.getSize());
            int mismatches = 0;
            auto a = plugin->getParameters(), b = second->getParameters();
            for (int i = 0; i < std::min (a.size(), b.size()); ++i)
                if (std::abs (a[i]->getValue() - b[i]->getValue()) > 1.0e-4f)
                    ++mismatches;
            check (a.size() == b.size() && mismatches == 0, "a fresh instance restores the same state (" + juce::String (mismatches) + " mismatches)");
        }
    }

    // Sample-rate and block-size changes, as hosts do between songs
    {
        bool ok = true;
        for (auto [sr, block] : { std::pair<double, int> { 44100.0, 64 }, { 96000.0, 1024 }, { 192000.0, 2048 }, { 48000.0, 128 } })
        {
            plugin->releaseResources();
            plugin->setRateAndBufferSizeDetails (sr, block);
            plugin->prepareToPlay (sr, block);
            ok &= run (*plugin, sr, block, 1.0, nullptr) >= 0.0;
        }
        check (ok, "re-prepares at 44.1, 96, 192 and 48 kHz with 64 to 2048 sample blocks");
    }

    // Editor inside a real window
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (plugin->createEditorAndMakeActive());
        check (editor != nullptr, "creates its editor");
        if (editor != nullptr)
        {
            check (editor->getWidth() >= 400 && editor->getHeight() >= 500,
                   "editor size " + juce::String (editor->getWidth()) + " x " + juce::String (editor->getHeight()));
            {
                juce::DocumentWindow window ("Bruise host check", juce::Colours::black, 0);
                window.setUsingNativeTitleBar (true);
                window.setContentNonOwned (editor.get(), true);
                window.setVisible (true);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (1500);
                window.clearContentComponent();
            }
            plugin->editorBeingDeleted (editor.get());
            editor.reset();
            check (true, "editor shown in a window for 1.5 s and closed");
        }
    }

    plugin->releaseResources();
    plugin.reset();

    std::cout << "\n" << passes << " passed, " << failures << " failed" << std::endl;
    return failures;
}
