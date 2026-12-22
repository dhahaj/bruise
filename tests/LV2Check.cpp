// Loads the built LV2 bundle the way an LV2 host such as PiPedal does (reads its .ttl files, opens the
// binary, connects the ports by symbol) and checks that it works: its description and presets, its
// sound against the circuit analysis and the VST3, each quality level, every sample rate, hosts that
// misbehave, and how much CPU each quality takes on this machine.
//
// Plain C++ without JUCE, so it can be built for a Raspberry Pi and run there (or under qemu).
//
//   BruiseLV2Check path/to/bruise.lv2
//
// Exit code = number of failed checks.

#include "MiniTurtle.h"
#include "ReferenceData.h"
#include "TestSignals.h"
#include "lv2plugin/Ports.h"

#include <lv2/atom/atom.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/options/options.h>
#include <lv2/urid/urid.h>

#include <dlfcn.h>
#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace bru::testsig;
using miniturtle::Graph;
using miniturtle::Node;
namespace ns = miniturtle::ns;
namespace lv2p = bru::lv2;
namespace ref = bru::ref;

namespace
{
int failures = 0, passes = 0;

void check (bool ok, const std::string& what)
{
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    (ok ? passes : failures)++;
}

void info (const std::string& what) { std::cout << "  INFO  " << what << std::endl; }

void section (const char* name) { std::cout << "\n== " << name << " ==" << std::endl; }

std::string fmt (double v, int dp = 2)
{
    char b[64];
    std::snprintf (b, sizeof (b), "%.*f", dp, v);
    return b;
}

std::string signedDb (double v, int dp = 2) { return (v >= 0.0 ? "+" : "") + fmt (v, dp); }

// What BruiseTests measures through the VST3's processor ("Knobs and the mode toggle") for the
// same tones and settings: THD in % and levels in dB.
namespace vst3
{
    constexpr double thd[4] = { 0.15, 0.62, 23.86, 33.28 };   // Gain 0, 3, 6, 10; 220 Hz at -26 dBFS
    constexpr double thdTrimDown = 0.89, thdTrimUp = 32.84;   // Gain 6, In Trim -12 and +12 dB
    constexpr double toneLift = 15.05;                         // 5 kHz, Tone 0 -> 10
    constexpr double customBody = 2.58, customTop = -2.49;     // Custom minus Standard at Gain 5: 200 Hz, 10 kHz
    constexpr double softNote = 0.75;                          // defaults, 330 Hz at -30 dBFS, out minus in
}

// The Quality port's values.
constexpr int autoQ = 0, lowQ = 1, mediumQ = 2, highQ = 3, ultraQ = 4;
const char* qualityLabel (int v) { return lv2p::qualityLabels[v]; }

//==============================================================================
/** What a host learns from the bundle's .ttl files. */
struct Bundle
{
    struct Port
    {
        int index = -1;
        std::string symbol, name, designation;
        bool audio = false, control = false, input = false, output = false;
        double def = 0, min = 0, max = 0;
        std::set<std::string> props;
        std::map<int, std::string> choices;   // lv2:scalePoint value -> label
    };

    struct Preset
    {
        std::string uri, label;
        std::map<std::string, double> values;
    };

    std::string dir, binary;
    Graph manifest, all;
    std::vector<Port> ports;
    std::vector<Preset> presets;

    int index (const std::string& symbol) const
    {
        for (const auto& p : ports)
            if (p.symbol == symbol)
                return p.index;
        return -1;
    }

    const Port* port (const std::string& symbol) const
    {
        for (const auto& p : ports)
            if (p.symbol == symbol)
                return &p;
        return nullptr;
    }

    void load (const std::string& bundleDir)
    {
        dir = bundleDir;
        manifest.parseFile (dir + "/manifest.ttl");
        all.parseFile (dir + "/manifest.ttl");

        const auto plugin = miniturtle::iri (lv2p::pluginUri);
        binary = manifest.value (plugin, ns::lv2 + "binary");
        for (const auto& seeAlso : manifest.objects (plugin, ns::rdfs + "seeAlso"))
            all.parseFile (dir + "/" + seeAlso.value);

        // Presets live in the files the manifest points to.
        std::set<std::string> presetFiles;
        for (const auto& p : manifest.subjects (ns::rdf + "type", miniturtle::iri (ns::pset + "Preset")))
            for (const auto& f : manifest.objects (p, ns::rdfs + "seeAlso"))
                presetFiles.insert (f.value);
        for (const auto& f : presetFiles)
            all.parseFile (dir + "/" + f);

        for (const auto& b : all.objects (plugin, ns::lv2 + "port"))
        {
            Port p;
            p.index = std::stoi (all.value (b, ns::lv2 + "index", "-1"));
            p.symbol = all.value (b, ns::lv2 + "symbol");
            p.name = all.value (b, ns::lv2 + "name");
            p.designation = all.value (b, ns::lv2 + "designation");
            for (const auto& t : all.objects (b, ns::rdf + "type"))
            {
                p.audio   |= t.value == ns::lv2 + "AudioPort";
                p.control |= t.value == ns::lv2 + "ControlPort";
                p.input   |= t.value == ns::lv2 + "InputPort";
                p.output  |= t.value == ns::lv2 + "OutputPort";
            }
            p.def = std::stod (all.value (b, ns::lv2 + "default", "0"));
            p.min = std::stod (all.value (b, ns::lv2 + "minimum", "0"));
            p.max = std::stod (all.value (b, ns::lv2 + "maximum", "0"));
            for (const auto& pp : all.objects (b, ns::lv2 + "portProperty"))
                p.props.insert (pp.value);
            for (const auto& sp : all.objects (b, ns::lv2 + "scalePoint"))
                p.choices[std::stoi (all.value (sp, ns::rdf + "value", "-1"))] = all.value (sp, ns::rdfs + "label");
            ports.push_back (p);
        }

        std::set<std::string> seen;
        for (const auto& s : all.subjects (ns::rdf + "type", miniturtle::iri (ns::pset + "Preset")))
        {
            if (! seen.insert (s.value).second)
                continue;
            Preset pr;
            pr.uri = s.value;
            pr.label = all.value (s, ns::rdfs + "label");
            for (const auto& b : all.objects (s, ns::lv2 + "port"))
                pr.values[all.value (b, ns::lv2 + "symbol")] = std::stod (all.value (b, ns::pset + "value", "nan"));
            presets.push_back (pr);
        }
    }
};

//==============================================================================
/** The host side of the features the plug-in may ask for: urid:map and the block-length options. */
class HostFeatures
{
public:
    HostFeatures (int32_t maxBlock, int32_t nominalBlock) : maxLength (maxBlock), nominalLength (nominalBlock)
    {
        const LV2_URID intType = map (this, LV2_ATOM__Int);
        options[0] = { LV2_OPTIONS_INSTANCE, 0, map (this, LV2_BUF_SIZE__maxBlockLength), sizeof (int32_t), intType, &maxLength };
        options[1] = { LV2_OPTIONS_INSTANCE, 0, map (this, LV2_BUF_SIZE__nominalBlockLength), sizeof (int32_t), intType, &nominalLength };
        options[2] = { LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr };
        list[0] = &mapFeature;
        list[1] = &optionsFeature;
        list[2] = &boundedFeature;
        list[3] = nullptr;
    }

    HostFeatures (const HostFeatures&) = delete;
    HostFeatures& operator= (const HostFeatures&) = delete;

    const LV2_Feature* const* get() const { return list; }

private:
    static LV2_URID map (LV2_URID_Map_Handle h, const char* uri)
    {
        auto& self = *static_cast<HostFeatures*> (h);
        for (size_t i = 0; i < self.uris.size(); ++i)
            if (self.uris[i] == uri)
                return (LV2_URID) (i + 1);
        self.uris.emplace_back (uri);
        return (LV2_URID) self.uris.size();
    }

    std::vector<std::string> uris;
    int32_t maxLength, nominalLength;
    LV2_URID_Map urid { this, &HostFeatures::map };
    LV2_Options_Option options[3] {};
    LV2_Feature mapFeature { LV2_URID__map, &urid };
    LV2_Feature optionsFeature { LV2_OPTIONS__options, options };
    LV2_Feature boundedFeature { LV2_BUF_SIZE__boundedBlockLength, nullptr };
    const LV2_Feature* list[4] {};
};

const LV2_Feature* const noFeatures[] = { nullptr };

//==============================================================================
/** One running instance, wired up like a host does it. */
class Instance
{
public:
    Instance (const Bundle& b, const LV2_Descriptor* d, double rate, const LV2_Feature* const* features = nullptr)
        : bundle (b), desc (d), sampleRate (rate)
    {
        handle = d->instantiate (d, rate, b.dir.c_str(), features != nullptr ? features : noFeatures);
        if (handle == nullptr)
            return;

        in.assign (bufferSize, 0.0f);
        out.assign (bufferSize, 0.0f);
        values.assign (b.ports.size(), 0.0f);
        for (const auto& p : b.ports)
            if (p.control)
                values[(size_t) p.index] = p.input ? (float) p.def : -1.0f;
        connect (false);
        desc->activate (handle);
    }

    ~Instance()
    {
        if (handle != nullptr)
        {
            desc->deactivate (handle);
            desc->cleanup (handle);
        }
    }

    Instance (const Instance&) = delete;
    Instance& operator= (const Instance&) = delete;

    bool ok() const { return handle != nullptr; }
    void set (const std::string& symbol, float v) { values[(size_t) bundle.index (symbol)] = v; }
    float latency() const { return values[(size_t) bundle.index ("latency")]; }
    void reactivate() { desc->deactivate (handle); desc->activate (handle); }
    void runEmpty() { desc->run (handle, 0); }

    /** Hands the plug-in one buffer for both audio ports, as some hosts do. */
    void connect (bool inPlace)
    {
        for (const auto& p : bundle.ports)
        {
            void* data = nullptr;
            if (p.audio)
                data = (p.input && ! inPlace) ? in.data() : out.data();
            else if (p.control)
                data = &values[(size_t) p.index];
            desc->connect_port (handle, (uint32_t) p.index, data);
        }
        sameBuffer = inPlace;
    }

    /** Runs 'x' through in blocks of 'block' frames, or of random length 1..2048 when block is 0.
        'perBlock' runs before each block. */
    std::vector<float> process (const std::vector<float>& x, int block = 0, uint32_t seed = 99,
                                const std::function<void (size_t)>& perBlock = {})
    {
        std::vector<float> y (x.size());
        std::mt19937 rng (seed);
        for (size_t done = 0; done < x.size();)
        {
            size_t n = block > 0 ? (size_t) block : 1 + rng() % 2048;
            n = std::min ({ n, x.size() - done, bufferSize });
            if (perBlock)
                perBlock (done);
            std::copy (x.begin() + (long) done, x.begin() + (long) (done + n), sameBuffer ? out.begin() : in.begin());
            desc->run (handle, (uint32_t) n);
            std::copy (out.begin(), out.begin() + (long) n, y.begin() + (long) done);
            done += n;
        }
        return y;
    }

    double rate() const { return sampleRate; }

private:
    static constexpr size_t bufferSize = 8192;
    const Bundle& bundle;
    const LV2_Descriptor* desc;
    double sampleRate;
    LV2_Handle handle = nullptr;
    std::vector<float> in, out, values;
    bool sameBuffer = false;
};

//==============================================================================
struct Stats
{
    double peak = 0.0;
    bool finite = true;
};

Stats stats (const std::vector<float>& y, double sr, double from = 0.0)
{
    Stats s;
    for (size_t i = 0; i < y.size(); ++i)
    {
        s.finite &= std::isfinite (y[i]);
        if ((double) i >= from * sr)
            s.peak = std::max (s.peak, (double) std::abs (y[i]));
    }
    return s;
}

double maxDiff (const std::vector<float>& a, const std::vector<float>& b)
{
    double d = 0.0;
    for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
        d = std::max (d, (double) std::abs (a[i] - b[i]));
    return d;
}

bool fileExists (const std::string& path)
{
    struct stat st {};
    return ::stat (path.c_str(), &st) == 0 && S_ISREG (st.st_mode);
}

bool isIdentifier (const std::string& s)
{
    if (s.empty() || ! (std::isalpha ((unsigned char) s[0]) || s[0] == '_'))
        return false;
    for (char c : s)
        if (! (std::isalnum ((unsigned char) c) || c == '_'))
            return false;
    return true;
}

/** Sets every knob of an instance from a list of (symbol, value). */
void apply (Instance& inst, const std::vector<std::pair<const char*, float>>& settings)
{
    for (const auto& [symbol, v] : settings)
        inst.set (symbol, v);
}
} // namespace

//==============================================================================
int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: " << argv[0] << " path/to/bruise.lv2" << std::endl;
        return 2;
    }
    std::string dir = argv[1];
    while (dir.size() > 1 && dir.back() == '/')
        dir.pop_back();

    std::cout << "Bruise LV2 check: " << dir << std::endl;

    //--------------------------------------------------------------------------
    section ("What a host reads from the bundle");
    Bundle bundle;
    try
    {
        bundle.load (dir);
        check (true, "manifest.ttl, bruise.ttl and presets.ttl parse");
    }
    catch (const std::exception& e)
    {
        check (false, std::string ("the bundle's .ttl files parse: ") + e.what());
        std::cout << "\n" << passes << " passed, " << failures << " failed" << std::endl;
        return failures;
    }

    const auto plugin = miniturtle::iri (lv2p::pluginUri);
    const auto& g = bundle.all;
    check (bundle.manifest.has (plugin, ns::rdf + "type", miniturtle::iri (ns::lv2 + "Plugin")) && ! bundle.binary.empty()
               && fileExists (dir + "/" + bundle.binary),
           "the manifest lists " + std::string (lv2p::pluginUri) + " with its binary (" + bundle.binary + ")");
    check (g.value (plugin, ns::doap + "name") == "Bruise"
               && g.has (plugin, ns::rdf + "type", miniturtle::iri (ns::lv2 + "DistortionPlugin")),
           "it is called \"" + g.value (plugin, ns::doap + "name") + "\" and filed under Distortion");
    check (g.objects (plugin, ns::lv2 + "requiredFeature").empty(), "it asks the host for no features, so any LV2 host can load it");

    int audioIn = 0, audioOut = 0;
    std::set<int> indices;
    std::set<std::string> symbols;
    bool symbolsOk = true;
    for (const auto& p : bundle.ports)
    {
        audioIn += p.audio && p.input;
        audioOut += p.audio && p.output;
        indices.insert (p.index);
        symbolsOk &= isIdentifier (p.symbol) && symbols.insert (p.symbol).second && ! p.name.empty();
    }
    check ((int) bundle.ports.size() == (int) lv2p::numPorts && (int) indices.size() == (int) lv2p::numPorts
               && *indices.begin() == 0 && *indices.rbegin() == (int) lv2p::numPorts - 1,
           std::to_string (bundle.ports.size()) + " ports, numbered 0 to " + std::to_string (lv2p::numPorts - 1));
    check (symbolsOk, "every port has a unique, valid symbol and a name");
    check (audioIn == 1 && audioOut == 1 && bundle.index ("in") == (int) lv2p::audioIn && bundle.index ("out") == (int) lv2p::audioOut,
           "one audio input and one audio output: a mono pedal, which PiPedal accepts");

    std::string mismatch;
    for (const auto& c : lv2p::controls)
    {
        const auto* p = bundle.port (c.symbol);
        const bool same = p != nullptr && p->index == (int) c.port && p->control && p->input
                          && std::abs (p->min - c.minimum) < 1.0e-6 && std::abs (p->max - c.maximum) < 1.0e-6
                          && std::abs (p->def - c.defaultValue) < 1.0e-6 && (p->props.count (ns::lv2 + "integer") > 0) == c.integer;
        if (! same)
            mismatch += (mismatch.empty() ? "" : ", ") + std::string (c.symbol);
    }
    std::string names;
    for (const auto& c : lv2p::controls)
        if (const auto* p = bundle.port (c.symbol))
            names += (names.empty() ? "" : ", ") + p->name;
    check (mismatch.empty(), "the controls in the .ttl match the binary's: " + (mismatch.empty() ? names : "MISMATCH " + mismatch));

    const auto* lat = bundle.port ("latency");
    check (lat != nullptr && lat->index == (int) lv2p::latency && lat->control && lat->output
               && lat->designation == ns::lv2 + "latency" && lat->props.count (ns::lv2 + "reportsLatency") > 0
               && lat->props.count (ns::pprops + "notOnGUI") > 0,
           "latency is reported on a designated output port that hosts keep off their GUI");

    auto choicesOf = [] (const Bundle::Port* p)
    {
        std::string s;
        if (p != nullptr)
            for (const auto& [v, label] : p->choices)
                s += (s.empty() ? "" : " / ") + label;
        return s;
    };
    const auto* modePort = bundle.port ("mode");
    check (modePort != nullptr && modePort->props.count (ns::lv2 + "enumeration") > 0 && modePort->choices.size() == 2
               && modePort->choices.count (0) > 0 && modePort->choices.at (0) == "Standard" && modePort->choices.count (1) > 0
               && modePort->choices.at (1) == "Custom",
           "Mode is a named choice (" + choicesOf (modePort) + "), which PiPedal shows as a selector");
    const auto* qPort = bundle.port ("quality");
    bool qOk = qPort != nullptr && qPort->props.count (ns::lv2 + "enumeration") > 0 && qPort->props.count (ns::pprops + "expensive") > 0
               && qPort->choices.size() == (size_t) lv2p::numControls - 2;
    for (int i = 0; qOk && i < (int) qPort->choices.size(); ++i)
        qOk = qPort->choices.count (i) > 0 && qPort->choices.at (i) == lv2p::qualityLabels[i];
    check (qOk, "Quality is a named choice (" + choicesOf (qPort) + "), marked as costing CPU");

    //--------------------------------------------------------------------------
    section ("Factory presets");
    std::set<std::string> manifestPresets, filePresets, labels;
    for (const auto& s : bundle.manifest.subjects (ns::rdf + "type", miniturtle::iri (ns::pset + "Preset")))
        manifestPresets.insert (s.value);
    bool presetsOk = true;
    std::string presetIssue;
    for (const auto& pr : bundle.presets)
    {
        filePresets.insert (pr.uri);
        presetsOk &= ! pr.label.empty() && labels.insert (pr.label).second;
        for (const auto& c : lv2p::controls)
        {
            const bool wanted = c.port != lv2p::quality;
            const auto it = pr.values.find (c.symbol);
            if (wanted != (it != pr.values.end()) || (it != pr.values.end() && ! (it->second >= c.minimum && it->second <= c.maximum)))
            {
                presetsOk = false;
                presetIssue = pr.label + " / " + c.symbol;
            }
        }
        presetsOk &= pr.values.size() == (size_t) lv2p::numControls - 1;
    }
    check (bundle.presets.size() >= 12 && manifestPresets == filePresets,
           std::to_string (bundle.presets.size()) + " presets, each listed in the manifest");
    check (presetsOk, "each has a unique name and sets every control but Quality to a value in range" + (presetIssue.empty() ? "" : " (" + presetIssue + ")"));

    //--------------------------------------------------------------------------
    section ("Loading the binary");
    void* lib = ::dlopen ((dir + "/" + bundle.binary).c_str(), RTLD_NOW | RTLD_LOCAL);
    check (lib != nullptr, "dlopen with RTLD_NOW resolves every symbol" + std::string (lib == nullptr ? std::string (": ") + ::dlerror() : ""));
    if (lib == nullptr)
    {
        std::cout << "\n" << passes << " passed, " << failures << " failed" << std::endl;
        return failures;
    }
    using DescriptorFn = const LV2_Descriptor* (*) (uint32_t);
    auto descriptorFn = reinterpret_cast<DescriptorFn> (::dlsym (lib, "lv2_descriptor"));
    const LV2_Descriptor* desc = descriptorFn != nullptr ? descriptorFn (0) : nullptr;
    check (desc != nullptr && std::string (desc->URI) == lv2p::pluginUri && descriptorFn (1) == nullptr,
           "lv2_descriptor gives exactly one plug-in, " + std::string (desc != nullptr ? desc->URI : "(none)"));
    if (desc == nullptr)
        return failures + 1;

    HostFeatures features (1024, 128);
    {
        bool all = true;
        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        {
            Instance withFeatures (bundle, desc, rate, features.get()), bare (bundle, desc, rate);
            all &= withFeatures.ok() && bare.ok();
        }
        check (all, "instantiates at 44.1, 48, 88.2, 96 and 192 kHz, with the host's features and with none");
        Instance zero (bundle, desc, 0.0);
        check (! zero.ok(), "refuses a sample rate of 0 instead of misbehaving");

        std::string latencies;
        for (int q : { lowQ, mediumQ, highQ, ultraQ })
        {
            Instance inst (bundle, desc, 48000.0, features.get());
            inst.set ("quality", (float) q);
            inst.process (std::vector<float> (64, 0.0f), 64);
            latencies += (latencies.empty() ? "" : ", ") + std::string (qualityLabel (q)) + " " + fmt (inst.latency(), 0);
        }
        info ("latency at 48 kHz in samples: " + latencies);
    }

    // Which level Auto stands for here: the explicit setting whose output is identical.
    int autoPick = -1;
    {
        const auto probe = makeGuitar (48000.0, -12.0, 0.25);
        Instance a (bundle, desc, 48000.0, features.get());
        const auto ya = a.process (probe, 256);
        for (int q : { lowQ, mediumQ, highQ, ultraQ })
        {
            Instance e (bundle, desc, 48000.0, features.get());
            e.set ("quality", (float) q);
            if (! (maxDiff (ya, e.process (probe, 256)) > 0.0))
                autoPick = q;
        }
        check (autoPick > 0, "Quality Auto means " + std::string (autoPick > 0 ? qualityLabel (autoPick) : "(none of them)")
                                    + " on this computer (a Raspberry Pi 4: Low, a Pi 5: Medium, a PC: High)");
    }

    //--------------------------------------------------------------------------
    section ("Sound vs the independent circuit analysis (48 kHz, Quality High, -80 dBFS sine)");
    {
        double worst = 0.0;
        for (int k : { 0, 1, 2, 7 })
        {
            const auto& cs = ref::acCases[k];
            for (int i : { 3, 5, 7 })
            {
                Instance inst (bundle, desc, 48000.0, features.get());
                apply (inst, { { "gain", (float) (cs.gain * 10.0) }, { "tone", (float) (cs.tone * 10.0) },
                               { "level", (float) (cs.level * 10.0) }, { "mode", cs.mode == 'C' ? 1.0f : 0.0f }, { "quality", (float) highQ } });
                const auto t = analyseTone (inst.process (makeSine (48000.0, ref::acFreqs[i], -80.0, 1.2)), 48000.0, ref::acFreqs[i], 0.6);
                worst = std::max (worst, std::abs ((t.fundDb + 80.0) - cs.dbAnalog[i]));
            }
        }
        check (worst < 0.05, "matches the analog circuit within " + fmt (worst, 3)
                                 + " dB at 250 Hz, 1 kHz and 4 kHz (gain 0, 5 and 10 in Standard, 5 in Custom)");
    }

    //--------------------------------------------------------------------------
    section ("Drive, tone and mode, against the VST3 build (48 kHz, Quality High)");
    auto toneAt = [&] (const std::vector<std::pair<const char*, float>>& settings, double hz, double dbfs, int quality = highQ)
    {
        Instance inst (bundle, desc, 48000.0, features.get());
        inst.set ("quality", (float) quality);
        apply (inst, settings);
        return analyseTone (inst.process (makeSine (48000.0, hz, dbfs, 1.2)), 48000.0, hz, 0.6);
    };
    auto near = [] (double got, double want) { return std::abs (got - want) <= std::max (0.02, 0.02 * std::abs (want)); };
    {
        const auto& vst3Thd = vst3::thd;
        const float gains[4] = { 0.0f, 3.0f, 6.0f, 10.0f };
        std::string report;
        bool close = true;
        for (int k = 0; k < 4; ++k)
        {
            const double pct = 100.0 * toneAt ({ { "gain", gains[k] } }, 220.0, -26.0).thd;
            close &= near (pct, vst3Thd[k]);
            report += (report.empty() ? "" : ", ") + fmt (pct, 2) + "%";
        }
        check (close, "THD at Gain 0 / 3 / 6 / 10 (220 Hz, -26 dBFS): " + report + " (VST3: " + fmt (vst3Thd[0]) + "%, "
                          + fmt (vst3Thd[1]) + "%, " + fmt (vst3Thd[2]) + "%, " + fmt (vst3Thd[3]) + "%)");

        const double vst3Trim[2] = { vst3::thdTrimDown, vst3::thdTrimUp };
        const double down = 100.0 * toneAt ({ { "gain", 6.0f }, { "inTrim", -12.0f } }, 220.0, -26.0).thd;
        const double up = 100.0 * toneAt ({ { "gain", 6.0f }, { "inTrim", 12.0f } }, 220.0, -26.0).thd;
        check (near (down, vst3Trim[0]) && near (up, vst3Trim[1]), "In Trim -12 / +12 dB at Gain 6: THD " + fmt (down) + "% and " + fmt (up)
                                                                    + "% (VST3: " + fmt (vst3Trim[0]) + "% and " + fmt (vst3Trim[1]) + "%)");

        const double tUp = toneAt ({ { "tone", 10.0f } }, 5000.0, -60.0).fundDb, tDown = toneAt ({ { "tone", 0.0f } }, 5000.0, -60.0).fundDb;
        check (near (tUp - tDown, vst3::toneLift), "Tone 0 -> 10 lifts 5 kHz by " + fmt (tUp - tDown) + " dB (VST3: " + fmt (vst3::toneLift) + " dB)");

        const std::vector<std::pair<const char*, float>> std5 { { "gain", 5.0f } }, cus5 { { "gain", 5.0f }, { "mode", 1.0f } };
        const double body = toneAt (cus5, 200.0, -60.0).fundDb - toneAt (std5, 200.0, -60.0).fundDb;
        const double top = toneAt (cus5, 10000.0, -60.0).fundDb - toneAt (std5, 10000.0, -60.0).fundDb;
        check (near (body, vst3::customBody) && near (top, vst3::customTop),
               "Custom vs Standard at Gain 5: " + signedDb (body) + " dB at 200 Hz, " + signedDb (top) + " dB at 10 kHz (VST3: "
                   + signedDb (vst3::customBody) + " and " + signedDb (vst3::customTop) + " dB)");

        const double soft = toneAt ({}, 330.0, -30.0).fundDb + 30.0;
        check (near (soft, vst3::softNote), "on its defaults a soft 330 Hz note comes out " + signedDb (soft) + " dB (VST3: "
                                                 + signedDb (vst3::softNote) + " dB)");
    }

    //--------------------------------------------------------------------------
    section ("The quality levels (48 kHz)");
    {
        const auto guitar = makeGuitar (48000.0, -12.0, 4.0);
        auto play = [&] (int quality, const std::vector<std::pair<const char*, float>>& settings, const std::vector<float>& x)
        {
            Instance inst (bundle, desc, 48000.0, features.get());
            inst.set ("quality", (float) quality);
            apply (inst, settings);
            return inst.process (x);
        };
        const std::vector<std::pair<const char*, float>> blackAndBlue { { "gain", 6.0f }, { "tone", 4.5f }, { "level", 2.5f }, { "mode", 1.0f } };
        const double refLoud = ampRmsDb (play (highQ, blackAndBlue, guitar), 48000.0, 0.2);
        const double refThd = toneAt ({ { "gain", 6.0f } }, 220.0, -26.0, highQ).thd;
        double alias[5] {};
        for (int q : { lowQ, mediumQ, highQ, ultraQ })
        {
            const double loud = ampRmsDb (play (q, blackAndBlue, guitar), 48000.0, 0.2) - refLoud;
            const double thd = toneAt ({ { "gain", 6.0f } }, 220.0, -26.0, q).thd;
            const auto hot = play (q, { { "gain", 10.0f } }, makeSine (48000.0, 1318.5, -12.0, 1.4));
            alias[q] = inharmonicDb (hot, 48000.0, 1318.5, 0.6);
            check (std::abs (loud) < 0.2 && std::abs (thd - refThd) < 0.05 * refThd,
                   std::string (qualityLabel (q)) + (q == autoPick ? " (Auto here)" : "") + ": a guitar part " + signedDb (loud)
                       + " dB from High, THD " + fmt (100.0 * thd) + "% at Gain 6, aliasing of a hard-played high E at full gain "
                       + fmt (alias[q], 1) + " dB");
        }
        check (alias[1] > alias[2] && alias[2] > alias[3], "each step up in Quality cuts the aliasing");
    }

    //--------------------------------------------------------------------------
    section ("Every sample rate sounds the same (Quality High, guitar peaking at -12 dBFS)");
    {
        double refLoud = 0.0;
        bool same = true, first = true;
        std::string report;
        for (double rate : { 48000.0, 44100.0, 88200.0, 96000.0, 192000.0 })
        {
            Instance inst (bundle, desc, rate, features.get());
            inst.set ("quality", highQ);
            const auto y = inst.process (makeGuitar (rate, -12.0, 3.0));
            const auto s = stats (y, rate, 0.2);
            const double loud = ampRmsDb (y, rate, 0.2);
            if (first) { refLoud = loud; first = false; }
            same &= s.finite && s.peak < 1.0 && std::abs (loud - refLoud) < 0.1;
            report += (report.empty() ? "" : ", ") + fmt (rate / 1000.0, 1) + ": " + signedDb (loud - refLoud) + " dB";
        }
        check (same, "loudness relative to 48 kHz: " + report);
    }

    //--------------------------------------------------------------------------
    section ("Hosts that do things differently");
    {
        const auto guitar = makeGuitar (48000.0, -12.0, 2.0);
        Instance fixed (bundle, desc, 48000.0, features.get()), random (bundle, desc, 48000.0, features.get()),
            inPlace (bundle, desc, 48000.0, noFeatures);
        inPlace.connect (true);
        const auto a = fixed.process (guitar, 512), b = random.process (guitar, 0, 7), c = inPlace.process (guitar, 0, 11);
        check (maxDiff (a, b) < 1.0e-6, "random block sizes from 1 to 2048 give the same output as 512 (max diff " + fmt (maxDiff (a, b), 7) + ")");
        check (maxDiff (a, c) < 1.0e-6, "one buffer for input and output (in place) works too (max diff " + fmt (maxDiff (a, c), 7) + ")");

        fixed.runEmpty();
        check (true, "a run of zero frames is harmless");

        Instance quiet (bundle, desc, 48000.0, features.get());
        apply (quiet, { { "gain", 10.0f }, { "tone", 10.0f }, { "level", 10.0f }, { "mode", 1.0f } });
        const auto silence = quiet.process (std::vector<float> (96000, 0.0f));
        check (stats (silence, 48000.0, 0.5).finite && toDb (stats (silence, 48000.0, 0.5).peak) < -120.0,
               "silence in, silence out, every knob on 10 (" + fmt (toDb (stats (silence, 48000.0, 0.5).peak), 1) + " dBFS)");

        // Garbage in the input, then a tone: it must come back as if nothing happened.
        std::vector<float> nasty (48000, 0.0f);
        nasty[100] = std::numeric_limits<float>::quiet_NaN();
        nasty[2000] = std::numeric_limits<float>::infinity();
        nasty[3000] = -std::numeric_limits<float>::infinity();
        nasty[4000] = 1.0e30f;
        const auto tone = makeSine (48000.0, 440.0, -20.0, 1.0);
        Instance abused (bundle, desc, 48000.0, features.get()), fresh (bundle, desc, 48000.0, features.get());
        const auto junk = abused.process (nasty);
        const auto after = abused.process (tone), clean = fresh.process (tone);
        const double dA = ampRmsDb (after, 48000.0, 0.5), dC = ampRmsDb (clean, 48000.0, 0.5);
        check (stats (junk, 48000.0).finite && stats (after, 48000.0).finite && std::abs (dA - dC) < 0.3,
               "NaN, infinity and 1e30 in the input: the output stays finite and then plays as new (" + fmt (dA) + " vs " + fmt (dC) + " dB)");

        // Out-of-range and non-finite control values are clamped (NaN reads as the default), and
        // the choices round to the nearest one.
        Instance wild (bundle, desc, 48000.0, features.get()), tame (bundle, desc, 48000.0, features.get());
        apply (wild, { { "gain", 1.0e9f }, { "tone", -5.0f }, { "level", std::numeric_limits<float>::quiet_NaN() }, { "mode", 7.0f },
                       { "inTrim", 99.0f }, { "outTrim", -1.0e9f }, { "quality", -3.0f } });
        apply (tame, { { "gain", 10.0f }, { "tone", 0.0f }, { "level", 3.0f }, { "mode", 1.0f }, { "inTrim", 18.0f }, { "outTrim", -36.0f },
                       { "quality", (float) autoQ } });
        const auto w = wild.process (guitar), t = tame.process (guitar);
        check (stats (w, 48000.0).finite && maxDiff (w, t) < 1.0e-7, "out-of-range and NaN control values are clamped to the knobs' ranges");
        Instance between (bundle, desc, 48000.0, features.get()), whole (bundle, desc, 48000.0, features.get());
        apply (between, { { "mode", 0.7f }, { "quality", 0.8f } });
        apply (whole, { { "mode", 1.0f }, { "quality", (float) lowQ } });
        const auto b1 = between.process (guitar), b2 = whole.process (guitar);
        check (maxDiff (b1, b2) < 1.0e-7, "Mode and Quality round in-between values to the nearest choice");

        // deactivate + activate starts from scratch.
        Instance used (bundle, desc, 48000.0, features.get()), unused (bundle, desc, 48000.0, features.get());
        used.process (makeSine (48000.0, 82.0, 0.0, 1.0));
        used.reactivate();
        const auto r1 = used.process (guitar), r2 = unused.process (guitar);
        check (maxDiff (r1, r2) < 1.0e-7, "deactivate and activate reset it completely (max diff " + fmt (maxDiff (r1, r2), 7) + ")");
    }

    //--------------------------------------------------------------------------
    section ("Moving controls while playing");
    {
        const auto guitar = makeGuitar (48000.0, -12.0, 3.0);
        Instance inst (bundle, desc, 48000.0, features.get());
        std::set<int> latencies;
        const auto y = inst.process (guitar, 0, 3, [&] (size_t at)
        {
            inst.set ("quality", (float) ((at / 24000) % 5));
            if (inst.latency() >= 0.0f)   // the port reads -1 until the first run
                latencies.insert ((int) inst.latency());
        });
        const auto s = stats (y, 48000.0);
        std::string lats;
        for (int l : latencies)
            lats += (lats.empty() ? "" : ", ") + std::to_string (l);
        check (s.finite && s.peak < 1.0 && latencies.size() >= 3, "stepping Quality through Auto, Low, Medium, High and Ultra while playing: finite, peak "
                                                                      + fmt (toDb (s.peak), 1) + " dBFS, latency follows (" + lats + " samples)");

        Instance flip (bundle, desc, 48000.0, features.get());
        flip.set ("gain", 6.0f);
        const auto flipped = flip.process (guitar, 0, 5, [&] (size_t at) { flip.set ("mode", (at / 12000) % 2 == 0 ? 0.0f : 1.0f); });
        const auto fs = stats (flipped, 48000.0);
        check (fs.finite && fs.peak < 1.0, "flipping Mode every quarter second while playing: finite, peak " + fmt (toDb (fs.peak), 1) + " dBFS");

        Instance sweep (bundle, desc, 48000.0, features.get());
        const auto moved = sweep.process (guitar, 64, 0, [&] (size_t at)
        {
            const float ph = (float) at / 48000.0f;
            sweep.set ("gain", 5.0f + 5.0f * std::sin (ph * 2.1f));
            sweep.set ("tone", 5.0f + 5.0f * std::sin (ph * 3.3f));
            sweep.set ("level", 3.0f + 2.0f * std::sin (ph * 1.7f));
        });
        const auto ms = stats (moved, 48000.0);
        check (ms.finite && ms.peak < 1.0, "sweeping Gain, Tone and Level while playing: finite, peak " + fmt (toDb (ms.peak), 1) + " dBFS");
    }

    //--------------------------------------------------------------------------
    section ("Factory presets through the plug-in (guitar peaking at -12 dBFS, 48 kHz, Quality Auto)");
    {
        const auto guitar = makeGuitar (48000.0, -12.0);
        auto play = [&] (const Bundle::Preset& pr)
        {
            Instance inst (bundle, desc, 48000.0, features.get());
            for (const auto& [symbol, v] : pr.values)
                inst.set (symbol, (float) v);
            return inst.process (guitar);
        };
        double init = -200.0;
        for (const auto& pr : bundle.presets)
            if (pr.label == "Init")
                init = ampRmsDb (play (pr), 48000.0, 0.2);
        for (const auto& pr : bundle.presets)
        {
            const auto y = play (pr);
            const auto s = stats (y, 48000.0, 0.2);
            const double loud = ampRmsDb (y, 48000.0, 0.2);
            char line[160];
            std::snprintf (line, sizeof (line), "%-20s peak %6.2f dBFS, loudness %6.2f dB", pr.label.c_str(), toDb (s.peak), loud);
            check (s.finite && s.peak < 1.0 && std::abs (loud - init) < 6.0, line);
        }
    }

    //--------------------------------------------------------------------------
    section ("CPU on this machine (48 kHz, 128-frame blocks, mono; meaningless under an emulator)");
    {
        const double seconds = 3.0;
        const auto guitar = makeGuitar (48000.0, -12.0, seconds);
        for (int q : { lowQ, mediumQ, highQ, ultraQ })
        {
            Instance inst (bundle, desc, 48000.0, features.get());
            apply (inst, { { "gain", 6.0f }, { "tone", 4.5f }, { "level", 2.5f }, { "mode", 1.0f }, { "quality", (float) q } });
            inst.process (std::vector<float> (4800, 0.0f), 128);
            const auto t0 = std::chrono::steady_clock::now();
            inst.process (guitar, 128);
            const double pct = 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / seconds;
            char line[160];
            std::snprintf (line, sizeof (line), "%-7s %6.1f%% of one core%s", qualityLabel (q), pct, q == autoPick ? "   <- Auto" : "");
            info (line);
        }
        info ("The plug-ins on a pedalboard add up: keep the total well under 100% of one core, or pick a lower Quality.");
    }

    std::cout << "\n" << passes << " passed, " << failures << " failed" << std::endl;
    return failures;
}
