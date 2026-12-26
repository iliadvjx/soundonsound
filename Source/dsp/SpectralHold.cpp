#include "SpectralHold.h"

namespace aurora::dsp
{

SpectralHold::SpectralHold()
    : juce::Thread ("AuroraSpectralHoldWorker")
{
}

SpectralHold::~SpectralHold()
{
    shuttingDown.store (true, std::memory_order_release);
    signalThreadShouldExit();
    stopThread (3000);
}

void SpectralHold::initFftTables (int size)
{
    fftSize = size;
    numBins = fftSize / 2 + 1;
    hopSize = fftSize / 4; // 75% overlap

    log2N = 0;
    for (int s = fftSize; s > 1; s >>= 1)
        ++log2N;

    hannWindow.resize (static_cast<size_t> (fftSize));
    for (int n = 0; n < fftSize; ++n)
        hannWindow[static_cast<size_t> (n)] = static_cast<float> (0.5 * (1.0 - std::cos (kTwoPi * n / fftSize)));

    bitRev.resize (static_cast<size_t> (fftSize));
    for (int i = 0; i < fftSize; ++i)
    {
        int x = i;
        int r = 0;
        for (int b = 0; b < log2N; ++b)
        {
            r = (r << 1) | (x & 1);
            x >>= 1;
        }
        bitRev[static_cast<size_t> (i)] = r;
    }

    const int half = fftSize / 2;
    twiddleCos.resize (static_cast<size_t> (half));
    twiddleSin.resize (static_cast<size_t> (half));
    for (int k = 0; k < half; ++k)
    {
        const double angle = kTwoPi * static_cast<double> (k) / static_cast<double> (fftSize);
        twiddleCos[static_cast<size_t> (k)] = static_cast<float> (std::cos (angle));
        twiddleSin[static_cast<size_t> (k)] = static_cast<float> (std::sin (angle));
    }

    // Spread total butterflies over 90% of hopSize so every frame finishes reliably ahead of schedule
    const double totalButterflies = static_cast<double> (log2N) * static_cast<double> (fftSize / 2);
    butterPerSample = totalButterflies / std::max (1.0, static_cast<double> (hopSize) * 0.90);
}

void SpectralHold::prepare (double sampleRate)
{
    if (isThreadRunning())
    {
        shuttingDown.store (true, std::memory_order_release);
        signalThreadShouldExit();
        stopThread (3000);
    }

    sr = std::max (1000.0, sampleRate);
    // Spec: 8192 at 44.1/48 kHz, 16384 at 88.2/96 kHz (and above)
    const int targetFft = (sr >= 64000.0) ? 16384 : 8192;
    initFftTables (targetFft);

    // Preallocate max capture buffer (up to 8 s)
    const int maxCap = static_cast<int> (std::ceil (8.0 * sr));
    captureAudio.setSize (2, maxCap, false, true, false);

    for (auto& l : layers)
    {
        l.resize (numBins);
        l.peakBins.reserve (static_cast<size_t> (numBins));
    }
    pendingCapture.resize (numBins);
    pendingCapture.peakBins.reserve (static_cast<size_t> (numBins));

    curMagL.assign (static_cast<size_t> (numBins), 0.0f);
    curMagR.assign (static_cast<size_t> (numBins), 0.0f);
    targetMagL.assign (static_cast<size_t> (numBins), 0.0f);
    targetMagR.assign (static_cast<size_t> (numBins), 0.0f);
    curInstFreq.assign (static_cast<size_t> (numBins), 0.0f);
    curInitPhaseL.assign (static_cast<size_t> (numBins), 0.0f);
    curInitPhaseR.assign (static_cast<size_t> (numBins), 0.0f);
    curNearestPeak.assign (static_cast<size_t> (numBins), 0);
    runningPeakPhase.assign (static_cast<size_t> (numBins), 0.0f);

    // Deterministic pseudo-random seed per bin for gentle organic movement
    lfoSeed.resize (static_cast<size_t> (numBins));
    uint32_t rng = 0x51A7C0DEu;
    for (int k = 0; k < numBins; ++k)
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        lfoSeed[static_cast<size_t> (k)] = static_cast<float> (rng & 0xFFFFu) / 65535.0f;
    }

    for (auto& frame : olaFrames)
        frame.assign (static_cast<size_t> (fftSize), std::complex<float> (0.0f, 0.0f));
    workBuf.assign (static_cast<size_t> (fftSize), std::complex<float> (0.0f, 0.0f));

    outputEnv.prepare (sr, 30.0, 0.0);
    reset();

    shuttingDown.store (false, std::memory_order_release);
    captureJobPending.store (false, std::memory_order_release);
    captureReady.store (false, std::memory_order_release);
    workerBusy.store (false, std::memory_order_release);
    startThread (juce::Thread::Priority::normal);
}

void SpectralHold::reset() noexcept
{
    for (auto& l : layers)
        l.valid = false;
    activeLayerCount = 0;
    hasModel = false;
    modelBlending = false;
    std::fill (curMagL.begin(), curMagL.end(), 0.0f);
    std::fill (curMagR.begin(), curMagR.end(), 0.0f);
    std::fill (targetMagL.begin(), targetMagL.end(), 0.0f);
    std::fill (targetMagR.begin(), targetMagR.end(), 0.0f);
    std::fill (runningPeakPhase.begin(), runningPeakPhase.end(), 0.0f);

    for (auto& f : olaFrames)
        std::fill (f.begin(), f.end(), std::complex<float> (0.0f, 0.0f));
    olaFramePos.fill (0);
    olaFrameActive.fill (false);
    nextOlaSlot = 0;
    workInProgress = false;
    workReadyToCommit = false;
    ifftStage = 0;
    ifftButterflyIdx = 0;
    hopCounter = 0;
    butterAccum = 0.0;
    lfoTimeSec = 0.0;
    decayMult = 1.0;
    outputEnv.reset (0.0);
}

void SpectralHold::setParameters (double movementPct, double swellInMs, double changeTimeMs,
                                  double releaseTimeMs, double decaySeconds, bool isInfinite) noexcept
{
    movementParam = std::clamp (movementPct * 0.01, 0.0, 1.0);
    swellInMsParam = std::clamp (swellInMs, 10.0, 5000.0);
    changeTimeMsParam = std::clamp (changeTimeMs, 20.0, 5000.0);
    releaseTimeMsParam = std::clamp (releaseTimeMs, 20.0, 15000.0);
    decaySecondsParam = std::clamp (decaySeconds, 2.0, 120.0);
    isInfiniteParam = isInfinite;
    perSampleDecay = isInfiniteParam ? 1.0 : std::pow (10.0, -3.0 / (decaySecondsParam * sr));
}

bool SpectralHold::startCaptureFromRing (const CaptureRingBuffer& ring, int endSamplesAgo,
                                         int lengthSamples, bool layerMode) noexcept
{
    if (workerBusy.load (std::memory_order_acquire))
        return false; // Ignore overlapping job safely without stalling

    const int maxCap = captureAudio.getNumSamples();
    const int copyCount = std::clamp (lengthSamples, std::min (fftSize, maxCap), maxCap);
    ring.copyWindow (captureAudio.getWritePointer (0),
                     captureAudio.getWritePointer (1),
                     endSamplesAgo,
                     copyCount);

    captureSampleCount = copyCount;
    replaceOnApply = ! layerMode;
    decayMult = 1.0;

    captureReady.store (false, std::memory_order_relaxed);
    captureJobPending.store (true, std::memory_order_release);
    return true;
}

bool SpectralHold::undoLastLayer() noexcept
{
    if (activeLayerCount <= 0)
        return false;

    layers[static_cast<size_t> (activeLayerCount - 1)].valid = false;
    --activeLayerCount;

    if (activeLayerCount == 0)
    {
        triggerRelease();
    }
    else
    {
        rebuildActiveModel();
    }
    return true;
}

void SpectralHold::triggerRelease() noexcept
{
    activeLayerCount = 0;
    for (auto& l : layers)
        l.valid = false;
    outputEnv.setTarget (0.0, std::max (20.0, releaseTimeMsParam));
}

void SpectralHold::triggerPanic (double fadeMs) noexcept
{
    activeLayerCount = 0;
    for (auto& l : layers)
        l.valid = false;
    outputEnv.setTarget (0.0, std::max (10.0, fadeMs));
}

bool SpectralHold::isIdle() const noexcept
{
    return activeLayerCount == 0 && ! hasModel && outputEnv.current <= 1.0e-5 && ! outputEnv.isSmoothing();
}

void SpectralHold::rebuildActiveModel() noexcept
{
    if (activeLayerCount <= 0)
        return;

    const float comp = (activeLayerCount > 1) ? (1.0f / std::sqrt (static_cast<float> (activeLayerCount))) : 1.0f;
    std::fill (targetMagL.begin(), targetMagL.end(), 0.0f);
    std::fill (targetMagR.begin(), targetMagR.end(), 0.0f);

    for (int l = 0; l < activeLayerCount; ++l)
    {
        const auto& m = layers[static_cast<size_t> (l)];
        if (! m.valid)
            continue;
        for (int k = 0; k < numBins; ++k)
        {
            targetMagL[static_cast<size_t> (k)] += m.magL[static_cast<size_t> (k)] * comp;
            targetMagR[static_cast<size_t> (k)] += m.magR[static_cast<size_t> (k)] * comp;
        }
    }

    // Use newest layer's instantaneous frequency & peak structure
    const auto& newest = layers[static_cast<size_t> (activeLayerCount - 1)];
    std::copy (newest.instFreq.begin(), newest.instFreq.end(), curInstFreq.begin());
    std::copy (newest.initPhaseL.begin(), newest.initPhaseL.end(), curInitPhaseL.begin());
    std::copy (newest.initPhaseR.begin(), newest.initPhaseR.end(), curInitPhaseR.begin());
    std::copy (newest.nearestPeak.begin(), newest.nearestPeak.end(), curNearestPeak.begin());

    if (! hasModel)
    {
        std::copy (targetMagL.begin(), targetMagL.end(), curMagL.begin());
        std::copy (targetMagR.begin(), targetMagR.end(), curMagR.begin());
        std::copy (newest.initPhaseL.begin(), newest.initPhaseL.end(), runningPeakPhase.begin());
        hasModel = true;
        modelBlending = false;
        outputEnv.reset (0.0);
        outputEnv.setTarget (1.0, std::max (10.0, swellInMsParam));
        hopCounter = hopSize; // Start first synthesis frame immediately
    }
    else
    {
        modelBlending = true;
        modelBlendPos = 0;
        modelBlendSamples = std::max (1, static_cast<int> (std::llround (changeTimeMsParam * 0.001 * sr)));
        outputEnv.setTarget (1.0, std::max (20.0, std::min (changeTimeMsParam, swellInMsParam)));
    }
}

void SpectralHold::beginNextSynthesisHop() noexcept
{
    if (! hasModel)
        return;

    const double hopSec = static_cast<double> (hopSize) / sr;
    lfoTimeSec += hopSec;

    // Step 1: advance peak phases by instantaneous frequency & apply subtle organic movement
    const double mov = movementParam;

    // Blend current magnitudes smoothly toward target magnitudes during Replace/Layer
    if (modelBlending)
    {
        const float alpha = std::clamp (static_cast<float> (hopSize) / static_cast<float> (std::max (hopSize, modelBlendSamples - modelBlendPos)),
                                        0.0f, 1.0f);
        for (int k = 0; k < numBins; ++k)
        {
            const auto uk = static_cast<size_t> (k);
            curMagL[uk] += (targetMagL[uk] - curMagL[uk]) * alpha;
            curMagR[uk] += (targetMagR[uk] - curMagR[uk]) * alpha;
        }
        modelBlendPos += hopSize;
        if (modelBlendPos >= modelBlendSamples)
        {
            std::copy (targetMagL.begin(), targetMagL.end(), curMagL.begin());
            std::copy (targetMagR.begin(), targetMagR.end(), curMagR.begin());
            modelBlending = false;
        }
    }

    // Advance running phases on every bin (peaks advance freely; neighbors lock to peak)
    for (int k = 0; k < numBins; ++k)
    {
        const auto uk = static_cast<size_t> (k);
        if (curNearestPeak[uk] == k)
        {
            double p = static_cast<double> (runningPeakPhase[uk]) + static_cast<double> (curInstFreq[uk]) * static_cast<double> (hopSize);
            runningPeakPhase[uk] = static_cast<float> (wrapPhase (p));
        }
    }

    // Pack L & R real signals into ONE complex spectrum: Z[k] = S_L[k] + i * S_R[k]
    std::fill (workBuf.begin(), workBuf.end(), std::complex<float> (0.0f, 0.0f));

    for (int k = 0; k < numBins; ++k)
    {
        const auto uk = static_cast<size_t> (k);
        const float seed = lfoSeed[uk];
        const double lfoRate = 0.08 + 0.24 * seed;
        const double lfoAngle = kTwoPi * lfoRate * lfoTimeSec + kTwoPi * seed;

        // Subtle magnitude breathing (max +/-12% at 100% movement)
        const double magModL = 1.0 + mov * 0.12 * std::sin (lfoAngle);
        const double magModR = 1.0 + mov * 0.12 * std::sin (lfoAngle + 0.9); // subtle L/R decorrelation

        const float mL = curMagL[uk] * static_cast<float> (magModL);
        const float mR = curMagR[uk] * static_cast<float> (magModR);

        // Identity phase locking around spectral peak
        const int pk = std::clamp (curNearestPeak[uk], 0, numBins - 1);
        const auto upk = static_cast<size_t> (pk);
        const double basePhase = static_cast<double> (runningPeakPhase[upk]);
        const double phaseDeltaL = static_cast<double> (curInitPhaseL[uk] - curInitPhaseL[upk]);
        const double phaseDeltaR = static_cast<double> (curInitPhaseR[uk] - curInitPhaseR[upk]);

        // Gentle mono-compatible phase shimmer
        const double shimmer = mov * 0.14 * std::cos (lfoAngle * 0.7 + 1.3);
        const double phL = basePhase + phaseDeltaL + shimmer;
        const double phR = basePhase + phaseDeltaR - shimmer * 0.5;

        std::complex<float> sL (mL * static_cast<float> (std::cos (phL)),
                                mL * static_cast<float> (std::sin (phL)));
        std::complex<float> sR (mR * static_cast<float> (std::cos (phR)),
                                mR * static_cast<float> (std::sin (phR)));

        if (k == 0 || k == numBins - 1)
        {
            sL.imag (0.0f);
            sR.imag (0.0f);
            workBuf[static_cast<size_t> (bitRev[uk])] = std::complex<float> (sL.real(), sR.real());
        }
        else
        {
            // Z[k] = S_L[k] + i * S_R[k]
            const std::complex<float> iSr (-sR.imag(), sR.real());
            const std::complex<float> zk = sL + iSr;
            workBuf[static_cast<size_t> (bitRev[uk])] = zk;

            // Z[N-k] = conj(S_L[k]) + i * conj(S_R[k])
            const std::complex<float> sLc = std::conj (sL);
            const std::complex<float> sRc = std::conj (sR);
            const std::complex<float> iSrc (-sRc.imag(), sRc.real());
            const std::complex<float> znk = sLc + iSrc;
            workBuf[static_cast<size_t> (bitRev[static_cast<size_t> (fftSize - k)])] = znk;
        }
    }

    ifftStage = 0;
    ifftButterflyIdx = 0;
    butterAccum = 0.0;
    workInProgress = true;
    workReadyToCommit = false;
}

void SpectralHold::advanceSynthesisButterflies (int budget) noexcept
{
    if (! workInProgress || budget <= 0)
        return;

    const int halfTotal = fftSize / 2;
    int done = 0;

    while (done < budget && ifftStage < log2N)
    {
        const int half = 1 << ifftStage;
        const int step = half << 1;
        const int twiddleStride = fftSize / step;

        while (done < budget && ifftButterflyIdx < halfTotal)
        {
            const int group = ifftButterflyIdx / half;
            const int j = ifftButterflyIdx % half;
            const int i0 = group * step + j;
            const int i1 = i0 + half;

            const int twIdx = j * twiddleStride;
            const float wr = twiddleCos[static_cast<size_t> (twIdx)];
            const float wi = twiddleSin[static_cast<size_t> (twIdx)]; // +sin for inverse FFT

            const auto u = workBuf[static_cast<size_t> (i0)];
            const auto t = workBuf[static_cast<size_t> (i1)];
            const std::complex<float> v (t.real() * wr - t.imag() * wi,
                                         t.real() * wi + t.imag() * wr);

            workBuf[static_cast<size_t> (i0)] = u + v;
            workBuf[static_cast<size_t> (i1)] = u - v;

            ++ifftButterflyIdx;
            ++done;
        }

        if (ifftButterflyIdx >= halfTotal)
        {
            ifftButterflyIdx = 0;
            ++ifftStage;
        }
    }

    if (ifftStage >= log2N)
    {
        workInProgress = false;
        workReadyToCommit = true;
    }
}

void SpectralHold::commitCompletedSynthesisFrame() noexcept
{
    // Finish any remaining butterflies safely if called slightly early
    if (workInProgress)
        advanceSynthesisButterflies (log2N * fftSize);

    if (! workReadyToCommit)
        return;

    const int slot = nextOlaSlot;
    nextOlaSlot = (nextOlaSlot + 1) & 3;
    olaFrames[static_cast<size_t> (slot)].swap (workBuf);
    olaFramePos[static_cast<size_t> (slot)] = 0;
    olaFrameActive[static_cast<size_t> (slot)] = true;
    workReadyToCommit = false;
}

void SpectralHold::processStereo (double& outL, double& outR) noexcept
{
    outL = 0.0;
    outR = 0.0;

    // Pick up newly analyzed capture from worker thread (lock-free, O(1) swap, zero alloc)
    if (captureReady.exchange (false, std::memory_order_acquire))
    {
        if (replaceOnApply || activeLayerCount == 0)
        {
            std::swap (layers[0].magL, pendingCapture.magL);
            std::swap (layers[0].magR, pendingCapture.magR);
            std::swap (layers[0].instFreq, pendingCapture.instFreq);
            std::swap (layers[0].initPhaseL, pendingCapture.initPhaseL);
            std::swap (layers[0].initPhaseR, pendingCapture.initPhaseR);
            std::swap (layers[0].nearestPeak, pendingCapture.nearestPeak);
            layers[0].valid = true;
            for (int l = 1; l < kMaxLayers; ++l)
                layers[static_cast<size_t> (l)].valid = false;
            activeLayerCount = 1;
        }
        else
        {
            int dstSlot = activeLayerCount;
            if (activeLayerCount < kMaxLayers)
            {
                ++activeLayerCount;
            }
            else
            {
                // Rotate oldest layer out using O(1) vector swaps (zero alloc)
                for (int l = 0; l < kMaxLayers - 1; ++l)
                {
                    auto& a = layers[static_cast<size_t> (l)];
                    auto& b = layers[static_cast<size_t> (l + 1)];
                    std::swap (a.magL, b.magL);
                    std::swap (a.magR, b.magR);
                    std::swap (a.instFreq, b.instFreq);
                    std::swap (a.initPhaseL, b.initPhaseL);
                    std::swap (a.initPhaseR, b.initPhaseR);
                    std::swap (a.nearestPeak, b.nearestPeak);
                }
                dstSlot = kMaxLayers - 1;
            }
            auto& dst = layers[static_cast<size_t> (dstSlot)];
            std::swap (dst.magL, pendingCapture.magL);
            std::swap (dst.magR, pendingCapture.magR);
            std::swap (dst.instFreq, pendingCapture.instFreq);
            std::swap (dst.initPhaseL, pendingCapture.initPhaseL);
            std::swap (dst.initPhaseR, pendingCapture.initPhaseR);
            std::swap (dst.nearestPeak, pendingCapture.nearestPeak);
            dst.valid = true;
        }
        rebuildActiveModel();
    }

    const double env = outputEnv.next();
    if (! hasModel)
        return;

    if (! outputEnv.isSmoothing() && env <= 1.0e-5 && activeLayerCount == 0)
    {
        hasModel = false;
        olaFrameActive.fill (false);
        return;
    }

    // Spread IFFT butterfly work evenly across every sample of the hop
    if (hopCounter >= hopSize)
    {
        if (workInProgress || workReadyToCommit)
            commitCompletedSynthesisFrame();
        hopCounter = 0;
        beginNextSynthesisHop();
    }

    if (workInProgress)
    {
        butterAccum += butterPerSample;
        const int budget = static_cast<int> (butterAccum);
        if (budget > 0)
        {
            butterAccum -= static_cast<double> (budget);
            advanceSynthesisButterflies (budget);
        }
    }

    // Overlap-add across the 4 active Hann-windowed frames (unity gain = 2 / 3)
    const double norm = (2.0 / 3.0) / static_cast<double> (fftSize);
    double sumL = 0.0;
    double sumR = 0.0;
    for (int f = 0; f < 4; ++f)
    {
        if (! olaFrameActive[static_cast<size_t> (f)])
            continue;
        const int pos = olaFramePos[static_cast<size_t> (f)];
        if (pos >= 0 && pos < fftSize)
        {
            const float w = hannWindow[static_cast<size_t> (pos)];
            const auto& val = olaFrames[static_cast<size_t> (f)][static_cast<size_t> (pos)];
            sumL += static_cast<double> (val.real() * w);
            sumR += static_cast<double> (val.imag() * w);
            olaFramePos[static_cast<size_t> (f)] = pos + 1;
            if (pos + 1 >= fftSize)
                olaFrameActive[static_cast<size_t> (f)] = false;
        }
    }

    ++hopCounter;

    if (! isInfiniteParam)
        decayMult *= perSampleDecay;

    const double g = env * norm * decayMult;
    outL = sanitize (sumL * g);
    outR = sanitize (sumR * g);
}

void SpectralHold::runFullForwardFft (std::vector<std::complex<float>>& buf) const
{
    // In-place iterative radix-2 forward FFT (e^-i*theta)
    const int n = fftSize;
    for (int i = 0; i < n; ++i)
    {
        const int r = bitRev[static_cast<size_t> (i)];
        if (r > i)
            std::swap (buf[static_cast<size_t> (i)], buf[static_cast<size_t> (r)]);
    }

    for (int stage = 0; stage < log2N; ++stage)
    {
        const int half = 1 << stage;
        const int step = half << 1;
        const int twStride = n / step;

        for (int group = 0; group < n; group += step)
        {
            for (int j = 0; j < half; ++j)
            {
                const int twIdx = j * twStride;
                const float wr = twiddleCos[static_cast<size_t> (twIdx)];
                const float wi = -twiddleSin[static_cast<size_t> (twIdx)]; // -sin for forward FFT
                const auto u = buf[static_cast<size_t> (group + j)];
                const auto t = buf[static_cast<size_t> (group + j + half)];
                const std::complex<float> v (t.real() * wr - t.imag() * wi,
                                             t.real() * wi + t.imag() * wr);
                buf[static_cast<size_t> (group + j)] = u + v;
                buf[static_cast<size_t> (group + j + half)] = u - v;
            }
        }
    }
}

void SpectralHold::analyzePendingCapture()
{
    const int n = captureSampleCount;
    const float* pL = captureAudio.getReadPointer (0);
    const float* pR = captureAudio.getReadPointer (1);

    pendingCapture.resize (numBins);

    std::vector<std::complex<float>> fftL (static_cast<size_t> (fftSize));
    std::vector<std::complex<float>> fftR (static_cast<size_t> (fftSize));
    std::vector<double> prevPhaseL (static_cast<size_t> (numBins), 0.0);
    std::vector<double> sumMagL (static_cast<size_t> (numBins), 0.0);
    std::vector<double> sumMagR (static_cast<size_t> (numBins), 0.0);
    std::vector<double> sumFreq (static_cast<size_t> (numBins), 0.0);

    const int hop = hopSize;
    int frameCount = 0;
    int freqCount = 0;

    // Step across captured audio with 75% overlap Hann-windowed STFT frames
    const int maxStart = std::max (0, n - fftSize);
    for (int start = 0; start <= maxStart; start += hop)
    {
        if (threadShouldExit() || shuttingDown.load (std::memory_order_acquire))
            return;

        for (int i = 0; i < fftSize; ++i)
        {
            const float w = hannWindow[static_cast<size_t> (i)];
            const int srcIdx = start + i;
            const float sL = (srcIdx < n) ? pL[srcIdx] : 0.0f;
            const float sR = (srcIdx < n) ? pR[srcIdx] : 0.0f;
            fftL[static_cast<size_t> (i)] = std::complex<float> (sL * w, 0.0f);
            fftR[static_cast<size_t> (i)] = std::complex<float> (sR * w, 0.0f);
        }

        runFullForwardFft (fftL);
        runFullForwardFft (fftR);

        for (int k = 0; k < numBins; ++k)
        {
            const auto uk = static_cast<size_t> (k);
            const double mL = std::abs (fftL[uk]);
            const double mR = std::abs (fftR[uk]);
            sumMagL[uk] += mL;
            sumMagR[uk] += mR;

            const double phL = std::arg (fftL[uk]);
            const double phR = std::arg (fftR[uk]);

            if (frameCount == 0)
            {
                pendingCapture.initPhaseL[uk] = static_cast<float> (phL);
                pendingCapture.initPhaseR[uk] = static_cast<float> (phR);
            }
            else
            {
                // Expected phase advance for bin k over hop samples
                const double expected = kTwoPi * static_cast<double> (k) * static_cast<double> (hop) / static_cast<double> (fftSize);
                const double delta = wrapPhase (phL - prevPhaseL[uk] - expected);
                const double trueFreq = (expected + delta) / static_cast<double> (hop);
                sumFreq[uk] += trueFreq;
            }
            prevPhaseL[uk] = phL;
        }

        if (frameCount > 0)
            ++freqCount;
        ++frameCount;
    }

    if (frameCount == 0)
        return;

    const double invFrames = 1.0 / static_cast<double> (frameCount);
    for (int k = 0; k < numBins; ++k)
    {
        const auto uk = static_cast<size_t> (k);
        pendingCapture.magL[uk] = static_cast<float> (sumMagL[uk] * invFrames);
        pendingCapture.magR[uk] = static_cast<float> (sumMagR[uk] * invFrames);
        if (freqCount > 0)
            pendingCapture.instFreq[uk] = static_cast<float> (sumFreq[uk] / static_cast<double> (freqCount));
        else
            pendingCapture.instFreq[uk] = static_cast<float> (kTwoPi * static_cast<double> (k) / static_cast<double> (fftSize));
    }

    // Identify spectral peaks for identity phase locking
    pendingCapture.peakBins.clear();
    for (int k = 1; k < numBins - 1; ++k)
    {
        const auto uk = static_cast<size_t> (k);
        const float m = pendingCapture.magL[uk] + pendingCapture.magR[uk];
        const float mPrev = pendingCapture.magL[uk - 1] + pendingCapture.magR[uk - 1];
        const float mNext = pendingCapture.magL[uk + 1] + pendingCapture.magR[uk + 1];
        if (m > mPrev && m > mNext)
            pendingCapture.peakBins.push_back (k);
    }

    if (pendingCapture.peakBins.empty())
    {
        for (int k = 0; k < numBins; ++k)
            pendingCapture.nearestPeak[static_cast<size_t> (k)] = k;
    }
    else
    {
        size_t pIdx = 0;
        for (int k = 0; k < numBins; ++k)
        {
            while (pIdx + 1 < pendingCapture.peakBins.size())
            {
                const int dCur = std::abs (k - pendingCapture.peakBins[pIdx]);
                const int dNext = std::abs (k - pendingCapture.peakBins[pIdx + 1]);
                if (dNext < dCur)
                    ++pIdx;
                else
                    break;
            }
            pendingCapture.nearestPeak[static_cast<size_t> (k)] = pendingCapture.peakBins[pIdx];
        }
    }

    pendingCapture.valid = true;
    captureReady.store (true, std::memory_order_release);
}

void SpectralHold::run()
{
    while (! threadShouldExit() && ! shuttingDown.load (std::memory_order_acquire))
    {
        if (captureJobPending.exchange (false, std::memory_order_acq_rel))
        {
            workerBusy.store (true, std::memory_order_release);
            analyzePendingCapture();
            workerBusy.store (false, std::memory_order_release);
        }
        else
        {
            wait (2);
        }
    }
}

void SpectralHold::waitForWorker (int timeoutMs)
{
    const auto deadline = juce::Time::getMillisecondCounter() + static_cast<uint32_t> (std::max (10, timeoutMs));
    while ((captureJobPending.load (std::memory_order_acquire) || workerBusy.load (std::memory_order_acquire))
           && juce::Time::getMillisecondCounter() < deadline)
    {
        juce::Thread::sleep (2);
    }
}

} // namespace aurora::dsp
