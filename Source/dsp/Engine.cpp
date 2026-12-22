#include "Engine.h"

namespace bru
{
namespace
{
    constexpr int maxCtlInterval = 256;
}

int Engine::oversamplingFactor (double sampleRate, Quality q) noexcept
{
    const double target = minCircuitRate[(int) clampQuality (q)];
    int f = 1;
    while (sampleRate * f < target && f < 16)
        f *= 2;
    return f;
}

int Engine::latencyFor (Quality q) const noexcept
{
    auto* o = osUnits[(int) clampQuality (q)].get();
    return o != nullptr ? (int) std::lround (o->getLatencyInSamples()) : 0;
}

void Engine::prepare (double sampleRate, int maxBlockSize, Quality startQuality)
{
    baseRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock = std::max (1, maxBlockSize);

    using OS = juce::dsp::Oversampling<float>;
    int maxLat = 0;
    for (int q = 0; q < numQualities; ++q)
    {
        const int factor = oversamplingFactor (baseRate, (Quality) q);
        size_t stages = 0;
        while ((1 << stages) < factor)
            ++stages;
        osUnits[q] = std::make_unique<OS> ((size_t) Pedal::maxChannels, stages, OS::filterHalfBandPolyphaseIIR, true, true);
        osUnits[q]->initProcessing ((size_t) maxBlock);
        maxLat = std::max (maxLat, latencyFor ((Quality) q));
    }

    work.setSize (Pedal::maxChannels, maxBlock, false, true, false);
    volts.assign ((size_t) maxCtlInterval, 0.0);
    int size = 1;
    while (size < maxLat + maxBlock + 16)
        size <<= 1;
    for (auto& b : dryBuf)
        b.assign ((size_t) size, 0.0f);
    dryMask = size - 1;
    dryWrite = 0;

    inTrimSm.prepare (baseRate, 0.02);
    outTrimSm.prepare (baseRate, 0.02);
    bypassFade.prepare (baseRate, 0.015);
    duck.prepare (baseRate, 0.008);

    setupRate (clampQuality (startQuality));
    reset();
}

void Engine::setupRate (Quality q)
{
    activeQuality = q;
    os = osUnits[(int) q].get();
    osRate = baseRate * (double) os->getOversamplingFactor();
    // Turning a knob recompiles the blocks it sits in at the control rate, which costs the same
    // whatever the circuit rate. At the desktop rates that is 3000 times a second. Below them it
    // falls with the circuit rate (every 64 circuit samples: 750 a second at Low, 1500 at Medium),
    // so a knob turned on a Raspberry Pi costs it no more, in proportion, than on a desktop.
    ctlInterval = osRate >= minCircuitRate[(int) Quality::high] ? juce::jlimit (8, maxCtlInterval, (int) std::lround (osRate / 3000.0))
                                                                 : 64;
    const double ctlRate = osRate / ctlInterval;

    pedal.prepare (osRate);
    for (auto* s : { &gainSm, &toneSm, &levelSm })
        s->prepare (ctlRate, 0.025);
    modeRamp.prepare (ctlRate, modeFlipSeconds);
    ctlCountdown = 0;

    os->reset();
    latency.store (latencyFor (q));
}

void Engine::reset()
{
    pedal.reset();
    for (auto& o : osUnits)
        if (o != nullptr)
            o->reset();
    for (auto& b : dryBuf)
        std::fill (b.begin(), b.end(), 0.0f);
    work.clear();
    ctlCountdown = 0;
    firstBlock = true;
}

void Engine::controlUpdate (const EngineParams& p, bool snap) noexcept
{
    auto st = [snap] (CtlSmooth& s, double target) { return snap ? (s.v = target) : s.step (target); };
    Pedal::Controls c;
    c.gain = st (gainSm, clampv (p.gain, 0.0, 1.0));
    c.tone = st (toneSm, clampv (p.tone, 0.0, 1.0));
    c.level = st (levelSm, clampv (p.level, 0.0, 1.0));
    const double mode = p.custom ? 1.0 : 0.0;
    c.custom = snap ? (modeRamp.v = mode) : modeRamp.step (mode);
    pedal.setControls (c, snap);   // only recompiles the blocks a control moved
}

void Engine::process (float* const* io, int numIn, int numOut, int numSamples, const EngineParams& p) noexcept
{
    numIn = juce::jlimit (0, 2, numIn);
    numOut = juce::jlimit (0, 2, numOut);
    if (numSamples <= 0 || numOut == 0 || os == nullptr)
        return;

    if (numSamples > maxBlock)
    {
        const int numCh = std::max (numIn, numOut);
        for (int start = 0; start < numSamples; start += maxBlock)
        {
            float* ptrs[2] = { io[0] + start, numCh > 1 ? io[1] + start : nullptr };
            process (ptrs, numIn, numOut, std::min (maxBlock, numSamples - start), p);
        }
        return;
    }

    // ---- Quality changes: duck the output, swap at a block boundary.
    const Quality wanted = clampQuality (p.quality);
    if (firstBlock)
    {
        if (wanted != activeQuality)
            setupRate (wanted);
        duck.snap (1.0);
    }
    else if (wanted != activeQuality && duck.value <= 0.0)
    {
        setupRate (wanted);
        controlUpdate (p, true);
        pedal.reset();
        duck.setTarget (1.0);
    }
    else
    {
        duck.setTarget (wanted != activeQuality ? 0.0 : 1.0);
    }

    // ---- Host-rate targets
    inTrimSm.setTarget (dbToGain (p.inTrimDb));
    outTrimSm.setTarget (dbToGain (p.outTrimDb));
    bypassFade.setTarget (p.bypass ? 1.0 : 0.0);
    if (firstBlock)
    {
        inTrimSm.snap (inTrimSm.target);
        outTrimSm.snap (outTrimSm.target);
        bypassFade.snap (bypassFade.target);
        controlUpdate (p, true);
        ctlCountdown = ctlInterval;
        firstBlock = false;
    }

    // ---- 1. Volts at the input jack, a dry copy for the bypass, the input meter
    const int numCircuits = numIn >= 2 ? 2 : 1;
    const int lat = latency.load();
    float inPk = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float trim = (float) inTrimSm.next();
        for (int c = 0; c < numCircuits; ++c)
        {
            // NaN and infinity become silence, in the dry copy too (0 * NaN is still NaN, so a
            // poisoned dry sample would leak through the bypass crossfade even when it is off).
            const float raw = c < numIn ? io[c][i] : 0.0f;
            const float x = std::isfinite (raw) ? raw : 0.0f;
            if (c < numIn)
                dryBuf[c][(size_t) ((dryWrite + i) & dryMask)] = x;
            const float v = juce::jlimit (-inputCeiling, inputCeiling, x * trim);
            inPk = std::max (inPk, std::abs (v));
            work.setSample (c, i, (float) (v * inputVolts));
        }
    }

    // ---- 2. The circuit, oversampled, one control period at a time
    juce::dsp::AudioBlock<float> block (work.getArrayOfWritePointers(), (size_t) numCircuits, (size_t) numSamples);
    auto up = os->processSamplesUp (block);
    const int nOS = (int) up.getNumSamples();
    float* ch[2] = { up.getChannelPointer (0), numCircuits > 1 ? up.getChannelPointer (1) : nullptr };

    constexpr double toFs = 1.0 / outputVolts;
    double sum = 0.0;
    double* const v = volts.data();
    for (int i = 0; i < nOS;)
    {
        if (ctlCountdown <= 0)
        {
            controlUpdate (p, false);
            ctlCountdown = ctlInterval;
        }
        const int n = std::min (nOS - i, ctlCountdown);
        for (int c = 0; c < numCircuits; ++c)
        {
            float* x = ch[c] + i;
            for (int k = 0; k < n; ++k)
                v[k] = (double) x[k];
            pedal.process (c, v, n);
            for (int k = 0; k < n; ++k)
            {
                const double y = v[k] * toFs;
                sum += y;
                x[k] = (float) y;
            }
        }
        i += n;
        ctlCountdown -= n;
    }

    double diodePk = 0.0;
    for (int c = 0; c < numCircuits; ++c)
        diodePk = std::max (diodePk, pedal.takeDiodePeak (c));

    if (! std::isfinite (sum))
    {
        // Should never happen; if it ever does, recover instead of hissing NaNs forever.
        for (int c = 0; c < numCircuits; ++c)
            std::fill (ch[c], ch[c] + nOS, 0.0f);
        pedal.reset();
        os->reset();
        diodePk = 0.0;
        recoveries.fetch_add (1);
    }

    os->processSamplesDown (block);

    // ---- 3. Output trim, footswitch, every output channel
    float outPk = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const double trim = outTrimSm.next();
        const double bp = bypassFade.next();
        const double dk = duck.next();
        for (int c = 0; c < numOut; ++c)
        {
            const double wet = (double) work.getSample (std::min (c, numCircuits - 1), i) * trim;
            const double dry = numIn > 0 ? (double) dryBuf[std::min (c, numIn - 1)][(size_t) ((dryWrite + i - lat) & dryMask)] : 0.0;
            const float out = (float) ((wet + (dry - wet) * bp) * dk);
            io[c][i] = out;
            outPk = std::max (outPk, std::abs (out));
        }
    }
    dryWrite = (dryWrite + numSamples) & dryMask;

    // ---- 4. Meters
    MeterValues::raiseMax (meters.inPeak, inPk);
    MeterValues::raiseMax (meters.outPeak, outPk);
    MeterValues::raiseMax (meters.diodePeak, (float) (diodePk * 1000.0 * (1.0 - bypassFade.value)));
}
} // namespace bru
