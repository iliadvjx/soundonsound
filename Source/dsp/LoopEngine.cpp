#include "LoopEngine.h"

namespace aurora::dsp
{

LoopEngine::LoopEngine()
    : juce::Thread ("AuroraLoopSearchWorker")
{
}

LoopEngine::~LoopEngine()
{
    shuttingDown.store (true, std::memory_order_release);
    signalThreadShouldExit();
    stopThread (2000);
}

void LoopEngine::prepare (double sampleRate)
{
    // Stop worker safely before resizing buffers
    if (isThreadRunning())
    {
        shuttingDown.store (true, std::memory_order_release);
        signalThreadShouldExit();
        stopThread (2000);
    }

    sr = std::max (1000.0, sampleRate);
    maxMarginSamples = static_cast<int> (std::ceil (kSearchMarginSec * sr));
    maxStoredSamples = static_cast<int> (std::ceil (kMaxLoopSeconds * sr)) + 2 * maxMarginSamples + 16;

    for (auto& slot : slots)
    {
        slot.buffer.setSize (2, maxStoredSamples, false, true, false);
        slot.envGain.prepare (sr, 25.0, 0.0);
        slot.layerCompGain.prepare (sr, 45.0, 1.0);
        slot.reset();
    }

    nextLayerOrder = 1;
    activeLayerCount = 0;
    primarySlotIndex = -1;
    anySounding = false;
    perSampleDecay = isInfiniteParam ? 1.0 : std::pow (10.0, -3.0 / (std::max (2.0, decaySecondsParam) * sr));

    shuttingDown.store (false, std::memory_order_release);
    workerHasWork.store (false, std::memory_order_release);
    startThread (juce::Thread::Priority::normal);
}

void LoopEngine::reset() noexcept
{
    for (auto& slot : slots)
    {
        slot.reset();
        slot.buffer.clear();
    }
    activeLayerCount = 0;
    primarySlotIndex = -1;
    anySounding = false;
}

void LoopEngine::setParameters (double xfadeMs, double swellInMs, double changeTimeMs,
                                double releaseTimeMs, double decaySeconds, bool isInfinite) noexcept
{
    xfadeMsParam = std::clamp (xfadeMs, 10.0, 1000.0);
    swellInMsParam = std::clamp (swellInMs, 10.0, 5000.0);
    changeTimeMsParam = std::clamp (changeTimeMs, 20.0, 5000.0);
    releaseTimeMsParam = std::clamp (releaseTimeMs, 20.0, 15000.0);
    decaySecondsParam = std::clamp (decaySeconds, 2.0, 120.0);
    isInfiniteParam = isInfinite;

    if (isInfiniteParam)
        perSampleDecay = 1.0;
    else
        perSampleDecay = std::pow (10.0, -3.0 / (decaySecondsParam * sr));
}

int LoopEngine::findFreeSlot() noexcept
{
    // Prefer completely unused slot
    for (int i = 0; i < kPoolSize; ++i)
    {
        if (! slots[static_cast<size_t> (i)].inUse)
            return i;
    }

    // Otherwise reclaim the quietest retiring (non-active) slot
    int best = -1;
    double lowestGain = 2.0;
    for (int i = 0; i < kPoolSize; ++i)
    {
        const auto& s = slots[static_cast<size_t> (i)];
        if (! s.isActiveLayer && s.envGain.current < lowestGain)
        {
            lowestGain = s.envGain.current;
            best = i;
        }
    }

    if (best >= 0)
        return best;

    // Fallback: reclaim oldest active layer
    int oldestIdx = 0;
    int64_t oldestOrder = std::numeric_limits<int64_t>::max();
    for (int i = 0; i < kPoolSize; ++i)
    {
        const auto& s = slots[static_cast<size_t> (i)];
        if (s.layerOrder < oldestOrder)
        {
            oldestOrder = s.layerOrder;
            oldestIdx = i;
        }
    }
    return oldestIdx;
}

void LoopEngine::updateLayerCompensation (double rampMs) noexcept
{
    int count = 0;
    for (const auto& s : slots)
        if (s.inUse && s.isActiveLayer)
            ++count;

    activeLayerCount = count;
    const double comp = (count > 1) ? (1.0 / std::sqrt (static_cast<double> (count))) : 1.0;

    for (auto& s : slots)
    {
        if (s.inUse && s.isActiveLayer)
            s.layerCompGain.setTarget (comp, rampMs);
    }
}

bool LoopEngine::startCaptureFromRing (const CaptureRingBuffer& ring, int endSamplesAgo,
                                       int loopLengthSamples, bool layerMode, bool isMomentary) noexcept
{
    const int minLen = std::max (64, static_cast<int> (std::llround (0.250 * sr)));
    const int maxLen = static_cast<int> (std::llround (kMaxLoopSeconds * sr));
    const int clampedLen = std::clamp (loopLengthSamples, minLen, maxLen);

    // Determine whether we are replacing an existing chord or starting fresh / layering
    const bool hadActive = (activeLayerCount > 0);
    if (! layerMode)
    {
        // Fade out all previously active layers over Chord Change time (no gap, no level bump)
        const double fadeOutMs = hadActive ? changeTimeMsParam : 25.0;
        for (auto& s : slots)
        {
            if (s.inUse && s.isActiveLayer)
            {
                s.isActiveLayer = false;
                s.envGain.setTarget (0.0, fadeOutMs);
            }
        }
    }
    else
    {
        // Enforce kMaxLayers limit: if already at 4 active layers, retire the oldest active layer
        while (activeLayerCount >= kMaxLayers)
        {
            int oldestIdx = -1;
            int64_t oldestOrder = std::numeric_limits<int64_t>::max();
            for (int i = 0; i < kPoolSize; ++i)
            {
                const auto& s = slots[static_cast<size_t> (i)];
                if (s.inUse && s.isActiveLayer && s.layerOrder < oldestOrder)
                {
                    oldestOrder = s.layerOrder;
                    oldestIdx = i;
                }
            }
            if (oldestIdx < 0)
                break;
            slots[static_cast<size_t> (oldestIdx)].isActiveLayer = false;
            slots[static_cast<size_t> (oldestIdx)].envGain.setTarget (0.0, changeTimeMsParam);
            --activeLayerCount;
        }
    }

    const int idx = findFreeSlot();
    auto& slot = slots[static_cast<size_t> (idx)];
    slot.reset();

    const int margin = std::min (maxMarginSamples, std::max (0, endSamplesAgo));
    const int totalCopy = std::min (maxStoredSamples, clampedLen + 2 * margin);
    const int copyEndAgo = std::max (0, endSamplesAgo - margin);

    ring.copyWindow (slot.buffer.getWritePointer (0),
                     slot.buffer.getWritePointer (1),
                     copyEndAgo,
                     totalCopy);

    // Ensure margins are usable; default loop bounds sit safely inside totalCopy
    const int actualMargin = std::min (margin, std::max (0, (totalCopy - clampedLen) / 2));
    const int actualLen = std::max (minLen / 2, totalCopy - 2 * actualMargin);

    slot.totalSamples = totalCopy;
    slot.marginSamples = actualMargin;
    slot.loopStart = static_cast<double> (actualMargin);
    slot.loopEnd = static_cast<double> (actualMargin + actualLen);
    slot.playPos = slot.loopStart;
    slot.currentCorr = 0.5;
    slot.decayMult = 1.0;

    slot.inUse = true;
    slot.isActiveLayer = true;
    slot.layerOrder = nextLayerOrder++;

    const double fadeInMs = isMomentary ? std::min (swellInMsParam, 250.0)
                                        : ((! layerMode && hadActive) ? changeTimeMsParam : swellInMsParam);
    slot.envGain.reset (0.0);
    slot.envGain.setTarget (1.0, std::max (10.0, fadeInMs));
    slot.layerCompGain.reset (activeLayerCount > 0 ? 1.0 / std::sqrt (static_cast<double> (activeLayerCount + 1)) : 1.0);

    primarySlotIndex = idx;
    anySounding = true;
    updateLayerCompensation (std::max (20.0, fadeInMs));

    // Request lock-free cross-correlation search on worker thread
    slot.searchLength.store (actualLen, std::memory_order_relaxed);
    slot.searchMargin.store (actualMargin, std::memory_order_relaxed);
    slot.searchTotalSamples.store (totalCopy, std::memory_order_relaxed);
    slot.refinedReady.store (false, std::memory_order_relaxed);
    slot.searchRequested.store (true, std::memory_order_release);
    workerHasWork.store (true, std::memory_order_release);

    return true;
}

bool LoopEngine::undoLastLayer() noexcept
{
    int newestIdx = -1;
    int64_t newestOrder = -1;
    for (int i = 0; i < kPoolSize; ++i)
    {
        const auto& s = slots[static_cast<size_t> (i)];
        if (s.inUse && s.isActiveLayer && s.layerOrder > newestOrder)
        {
            newestOrder = s.layerOrder;
            newestIdx = i;
        }
    }

    if (newestIdx < 0)
        return false;

    auto& slot = slots[static_cast<size_t> (newestIdx)];
    slot.isActiveLayer = false;
    slot.envGain.setTarget (0.0, std::min (releaseTimeMsParam, 600.0));
    updateLayerCompensation (80.0);

    if (primarySlotIndex == newestIdx)
    {
        primarySlotIndex = -1;
        int64_t bestOrder = -1;
        for (int i = 0; i < kPoolSize; ++i)
        {
            const auto& s = slots[static_cast<size_t> (i)];
            if (s.inUse && s.isActiveLayer && s.layerOrder > bestOrder)
            {
                bestOrder = s.layerOrder;
                primarySlotIndex = i;
            }
        }
    }
    return true;
}

void LoopEngine::triggerRelease() noexcept
{
    for (auto& s : slots)
    {
        if (s.inUse)
        {
            s.isActiveLayer = false;
            s.envGain.setTarget (0.0, std::max (20.0, releaseTimeMsParam));
        }
    }
    activeLayerCount = 0;
}

void LoopEngine::triggerPanic (double fadeMs) noexcept
{
    const double ms = std::max (10.0, fadeMs);
    for (auto& s : slots)
    {
        if (s.inUse)
        {
            s.isActiveLayer = false;
            s.envGain.setTarget (0.0, ms);
        }
    }
    activeLayerCount = 0;
}

bool LoopEngine::isIdle() const noexcept
{
    return ! anySounding && activeLayerCount == 0;
}

double LoopEngine::readSlotSample (const LoopSlot& slot, int ch, double pos) const noexcept
{
    const int n = slot.totalSamples;
    if (n <= 4)
        return 0.0;

    double p = pos;
    while (p < 0.0)
        p += static_cast<double> (n);
    while (p >= static_cast<double> (n))
        p -= static_cast<double> (n);

    const int i1 = static_cast<int> (p);
    const int i0 = (i1 - 1 + n) % n;
    const int i2 = (i1 + 1) % n;
    const int i3 = (i1 + 2) % n;
    const double frac = p - static_cast<double> (i1);

    const float* data = slot.buffer.getReadPointer (ch);
    return hermite4 (data[i0], data[i1], data[i2], data[i3], frac);
}

void LoopEngine::renderSlotAtBounds (const LoopSlot& slot, double pos, double lStart, double lEnd,
                                     double corr, double xfadeSamples, double& outL, double& outR) const noexcept
{
    const double loopLen = std::max (16.0, lEnd - lStart);
    const double clampedXfade = std::clamp (xfadeSamples, 16.0, loopLen * 0.4);
    const double relPos = pos - lStart;

    if (relPos >= loopLen - clampedXfade && clampedXfade > 1.0)
    {
        const double t = std::clamp ((relPos - (loopLen - clampedXfade)) / clampedXfade, 0.0, 1.0);
        const double headPos = lStart + (relPos - (loopLen - clampedXfade));

        const double tailL = readSlotSample (slot, 0, pos);
        const double tailR = readSlotSample (slot, 1, pos);
        const double headL = readSlotSample (slot, 0, headPos);
        const double headR = readSlotSample (slot, 1, headPos);

        outL = correlationCrossfade (tailL, headL, t, corr);
        outR = correlationCrossfade (tailR, headR, t, corr);
    }
    else
    {
        outL = readSlotSample (slot, 0, pos);
        outR = readSlotSample (slot, 1, pos);
    }
}

void LoopEngine::processStereo (double& outL, double& outR) noexcept
{
    outL = 0.0;
    outR = 0.0;
    const double requestedXfadeSamples = xfadeMsParam * 0.001 * sr;
    bool sounding = false;

    for (auto& s : slots)
    {
        if (! s.inUse)
            continue;

        // Check if worker finished optimal cross-correlation loop points
        if (s.refinedReady.exchange (false, std::memory_order_acquire))
        {
            s.altStart = s.refinedStart.load (std::memory_order_relaxed);
            s.altEnd = s.refinedEnd.load (std::memory_order_relaxed);
            s.altCorr = s.refinedCorr.load (std::memory_order_relaxed);
            const double curLen = std::max (1.0, s.loopEnd - s.loopStart);
            const double altLen = std::max (1.0, s.altEnd - s.altStart);
            const double phaseNorm = std::clamp ((s.playPos - s.loopStart) / curLen, 0.0, 0.999);
            s.altPlayPos = s.altStart + phaseNorm * altLen;
            s.refineFadePos = 0;
            s.refineFadeLen = std::max (1, static_cast<int> (std::llround (0.045 * sr)));
            s.hasRefinedPending = true;
        }

        const double env = s.envGain.next();
        const double comp = s.layerCompGain.next();

        if (! s.isActiveLayer && ! s.envGain.isSmoothing() && env <= 1.0e-5)
        {
            // Do not recycle while worker is actively reading this slot
            if (! s.searchRequested.load (std::memory_order_acquire))
                s.reset();
            continue;
        }

        // Sustain decay (EXACTLY 1.0 in Infinite mode -> 0 dB drift)
        if (! isInfiniteParam)
            s.decayMult *= perSampleDecay;

        const double totalGain = env * comp * s.decayMult;
        if (totalGain <= 1.0e-6 && ! s.envGain.isSmoothing())
        {
            if (! s.isActiveLayer && ! s.searchRequested.load (std::memory_order_acquire))
                s.reset();
            continue;
        }

        double sL = 0.0, sR = 0.0;
        renderSlotAtBounds (s, s.playPos, s.loopStart, s.loopEnd, s.currentCorr, requestedXfadeSamples, sL, sR);

        // Advance playhead
        s.playPos += 1.0;
        if (s.playPos >= s.loopEnd)
        {
            const double loopLen = std::max (16.0, s.loopEnd - s.loopStart);
            const double clampedXfade = std::clamp (requestedXfadeSamples, 16.0, loopLen * 0.4);
            s.playPos = s.loopStart + clampedXfade;
            if (s.playPos >= s.loopEnd)
                s.playPos = s.loopStart;
        }

        // Crossfade smoothly if worker delivered refined loop bounds
        if (s.hasRefinedPending)
        {
            double aL = 0.0, aR = 0.0;
            renderSlotAtBounds (s, s.altPlayPos, s.altStart, s.altEnd, s.altCorr, requestedXfadeSamples, aL, aR);

            s.altPlayPos += 1.0;
            if (s.altPlayPos >= s.altEnd)
            {
                const double altLen = std::max (16.0, s.altEnd - s.altStart);
                const double clampedXfade = std::clamp (requestedXfadeSamples, 16.0, altLen * 0.4);
                s.altPlayPos = s.altStart + clampedXfade;
            }

            const double t = static_cast<double> (s.refineFadePos) / static_cast<double> (s.refineFadeLen);
            const double wNew = std::sin (0.5 * kPi * t);
            const double wOld = std::cos (0.5 * kPi * t);
            sL = sL * wOld + aL * wNew;
            sR = sR * wOld + aR * wNew;

            ++s.refineFadePos;
            if (s.refineFadePos >= s.refineFadeLen)
            {
                s.loopStart = s.altStart;
                s.loopEnd = s.altEnd;
                s.currentCorr = s.altCorr;
                s.playPos = s.altPlayPos;
                s.hasRefinedPending = false;
            }
        }

        outL += sanitize (sL * totalGain);
        outR += sanitize (sR * totalGain);
        sounding = true;
    }

    anySounding = sounding;
}

void LoopEngine::updateWaveformSnapshot (WaveformSnapshot& snap) const noexcept
{
    snap.activeLayers.store (activeLayerCount, std::memory_order_relaxed);

    if (primarySlotIndex < 0 || primarySlotIndex >= kPoolSize)
    {
        snap.hasContent.store (false, std::memory_order_relaxed);
        return;
    }

    const auto& s = slots[static_cast<size_t> (primarySlotIndex)];
    if (! s.inUse || s.totalSamples <= 0)
    {
        snap.hasContent.store (false, std::memory_order_relaxed);
        return;
    }

    snap.hasContent.store (true, std::memory_order_relaxed);

    const double total = static_cast<double> (std::max (1, s.totalSamples));
    const double loopLen = std::max (16.0, s.loopEnd - s.loopStart);
    const double clampedXfade = std::clamp (xfadeMsParam * 0.001 * sr, 16.0, loopLen * 0.4);

    snap.loopStartNorm.store (static_cast<float> (std::clamp (s.loopStart / total, 0.0, 1.0)), std::memory_order_relaxed);
    snap.loopEndNorm.store (static_cast<float> (std::clamp (s.loopEnd / total, 0.0, 1.0)), std::memory_order_relaxed);
    snap.xfadeNorm.store (static_cast<float> (std::clamp (clampedXfade / total, 0.0, 0.5)), std::memory_order_relaxed);
    snap.playheadNorm.store (static_cast<float> (std::clamp (s.playPos / total, 0.0, 1.0)), std::memory_order_relaxed);

    const int numBins = WaveformSnapshot::kNumBins;
    const float* pL = s.buffer.getReadPointer (0);
    const float* pR = s.buffer.getReadPointer (1);
    const int binLen = std::max (1, s.totalSamples / numBins);

    for (int b = 0; b < numBins; ++b)
    {
        const int start = b * binLen;
        const int end = std::min (s.totalSamples, start + binLen);
        float pk = 0.0f;
        // Stride for fast UI visualization
        const int stride = std::max (1, (end - start) / 64);
        for (int i = start; i < end; i += stride)
        {
            const float v = std::max (std::abs (pL[i]), std::abs (pR[i]));
            if (v > pk)
                pk = v;
        }
        snap.peaks[static_cast<size_t> (b)].store (pk, std::memory_order_relaxed);
    }
}

void LoopEngine::run()
{
    while (! threadShouldExit() && ! shuttingDown.load (std::memory_order_acquire))
    {
        if (workerHasWork.exchange (false, std::memory_order_acq_rel))
        {
            for (auto& slot : slots)
            {
                if (threadShouldExit() || shuttingDown.load (std::memory_order_acquire))
                    return;

                if (slot.searchRequested.load (std::memory_order_acquire))
                {
                    performCrossCorrelation (slot);
                    slot.searchRequested.store (false, std::memory_order_release);
                }
            }
        }
        else
        {
            wait (2);
        }
    }
}

void LoopEngine::performCrossCorrelation (LoopSlot& slot)
{
    const int total = slot.searchTotalSamples.load (std::memory_order_relaxed);
    const int margin = slot.searchMargin.load (std::memory_order_relaxed);
    const int loopLen = slot.searchLength.load (std::memory_order_relaxed);

    if (total <= 64 || loopLen <= 64)
        return;

    const int corrWin = std::clamp (static_cast<int> (std::llround (0.045 * sr)), 64, std::min (4096, loopLen / 4));
    const int maxSearch = std::clamp (static_cast<int> (std::llround (0.050 * sr)), 0, margin);
    const int coarseStep = std::max (1, static_cast<int> (sr / 6000.0)); // ~8 samples at 48k

    const float* pL = slot.buffer.getReadPointer (0);
    const float* pR = slot.buffer.getReadPointer (1);

    const int headStart = margin;
    const int tailNominal = margin + loopLen - corrWin;

    if (headStart + corrWin >= total || tailNominal < 0 || tailNominal + corrWin >= total)
        return;

    // Precompute head energy once
    double headEnergy = 1.0e-12;
    for (int i = 0; i < corrWin; ++i)
    {
        const double h = 0.5 * (static_cast<double> (pL[headStart + i]) + static_cast<double> (pR[headStart + i]));
        headEnergy += h * h;
    }

    auto computeCorr = [&] (int tailStart) -> double
    {
        if (tailStart < headStart + corrWin || tailStart + corrWin >= total)
            return -1.0;

        double dot = 0.0;
        double tailEnergy = 1.0e-12;
        for (int i = 0; i < corrWin; ++i)
        {
            const double h = 0.5 * (static_cast<double> (pL[headStart + i]) + static_cast<double> (pR[headStart + i]));
            const double t = 0.5 * (static_cast<double> (pL[tailStart + i]) + static_cast<double> (pR[tailStart + i]));
            dot += h * t;
            tailEnergy += t * t;
        }
        return dot / std::sqrt (headEnergy * tailEnergy);
    };

    double bestCorr = -2.0;
    int bestOffset = 0;

    // Coarse search across +/-50 ms
    for (int off = -maxSearch; off <= maxSearch; off += coarseStep)
    {
        const double r = computeCorr (tailNominal + off);
        if (r > bestCorr)
        {
            bestCorr = r;
            bestOffset = off;
        }
    }

    // Fine single-sample refinement around coarse optimum
    const int refineLo = std::max (-maxSearch, bestOffset - coarseStep);
    const int refineHi = std::min (maxSearch, bestOffset + coarseStep);
    for (int off = refineLo; off <= refineHi; ++off)
    {
        const double r = computeCorr (tailNominal + off);
        if (r > bestCorr)
        {
            bestCorr = r;
            bestOffset = off;
        }
    }

    const int bestEnd = std::clamp (margin + loopLen + bestOffset,
                                    headStart + std::max (64, loopLen / 2),
                                    total - 2);

    slot.refinedStart.store (static_cast<double> (headStart), std::memory_order_relaxed);
    slot.refinedEnd.store (static_cast<double> (bestEnd), std::memory_order_relaxed);
    slot.refinedCorr.store (std::clamp (bestCorr, 0.0, 1.0), std::memory_order_relaxed);
    slot.refinedReady.store (true, std::memory_order_release);
}

void LoopEngine::waitForWorker (int timeoutMs)
{
    const auto deadline = juce::Time::getMillisecondCounter() + static_cast<uint32_t> (std::max (10, timeoutMs));
    while (workerHasWork.load (std::memory_order_acquire) && juce::Time::getMillisecondCounter() < deadline)
        juce::Thread::sleep (2);

    for (auto& s : slots)
    {
        while (s.searchRequested.load (std::memory_order_acquire) && juce::Time::getMillisecondCounter() < deadline)
            juce::Thread::sleep (2);
    }
}

} // namespace aurora::dsp
