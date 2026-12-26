#pragma once

#include "DspCommon.h"
#include "RingBuffer.h"
#include <complex>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

namespace aurora::dsp
{

// HOLD Engine B: "Smooth" (no audible repetition)
// - STFT spectral freeze with Hann window
// - FFT 8192 at <= 48 kHz, FFT 16384 at >= 88.2 kHz
// - 75% overlap (hop = fftSize / 4)
// - Averaged bin magnitudes over captured frames
// - Instantaneous frequency phase advancement + identity phase locking around peaks
// - Movement control adds subtle slow organic magnitude & phase drift
// - Subtle L/R decorrelation using a single packed complex IFFT (half CPU)
// - Synthesis IFFT butterfly stages are spread EVENLY across every sample of each hop
//   (zero CPU spikes even at buffer size 1..64!)
// - Analysis runs lock-free on a worker thread
// - Up to 4 layers with gain compensation + Undo Last Layer
class SpectralHold : private juce::Thread
{
public:
    SpectralHold();
    ~SpectralHold() override;

    void prepare (double sampleRate);
    void reset() noexcept;

    void setParameters (double movementPct, double swellInMs, double changeTimeMs,
                        double releaseTimeMs, double decaySeconds, bool isInfinite) noexcept;

    bool startCaptureFromRing (const CaptureRingBuffer& ring, int endSamplesAgo,
                               int lengthSamples, bool layerMode) noexcept;
    bool undoLastLayer() noexcept;
    void triggerRelease() noexcept;
    void triggerPanic (double fadeMs = 50.0) noexcept;

    bool isIdle() const noexcept;
    int getActiveLayerCount() const noexcept { return activeLayerCount; }
    bool hasAnySounding() const noexcept { return outputEnv.current > 1.0e-5 || activeLayerCount > 0; }

    void processStereo (double& outL, double& outR) noexcept;
    void waitForWorker (int timeoutMs = 3000);

    int getFftSize() const noexcept { return fftSize; }

private:
    struct SpectralModel
    {
        std::vector<float> magL;
        std::vector<float> magR;
        std::vector<float> instFreq;     // radians per sample
        std::vector<float> initPhaseL;
        std::vector<float> initPhaseR;
        std::vector<int> nearestPeak;    // index of locking peak for each bin
        std::vector<int> peakBins;
        bool valid = false;

        void resize (int numBins)
        {
            const auto n = static_cast<size_t> (numBins);
            magL.assign (n, 0.0f);
            magR.assign (n, 0.0f);
            instFreq.assign (n, 0.0f);
            initPhaseL.assign (n, 0.0f);
            initPhaseR.assign (n, 0.0f);
            nearestPeak.assign (n, 0);
            peakBins.clear();
            valid = false;
        }
    };

    void run() override;
    void analyzePendingCapture();
    void rebuildActiveModel() noexcept;
    void initFftTables (int size);
    void runFullForwardFft (std::vector<std::complex<float>>& buf) const;
    void beginNextSynthesisHop() noexcept;
    void advanceSynthesisButterflies (int budget) noexcept;
    void commitCompletedSynthesisFrame() noexcept;

    static double wrapPhase (double p) noexcept
    {
        while (p > kPi) p -= kTwoPi;
        while (p < -kPi) p += kTwoPi;
        return p;
    }

    double sr = 48000.0;
    int fftSize = 8192;
    int log2N = 13;
    int numBins = 4097;
    int hopSize = 2048;

    // Precomputed FFT tables
    std::vector<float> hannWindow;
    std::vector<int> bitRev;
    std::vector<float> twiddleCos;   // size fftSize / 2 (for inverse FFT: +sin)
    std::vector<float> twiddleSin;

    // Active & pending spectral layers (worker writes to pendingModel, audio thread swaps atomically)
    std::array<SpectralModel, kMaxLayers> layers;
    int activeLayerCount = 0;
    bool replaceOnApply = true;
    SpectralModel pendingCapture;
    std::atomic<bool> captureJobPending { false };
    std::atomic<bool> captureReady { false };
    std::atomic<bool> workerBusy { false };
    std::atomic<bool> shuttingDown { false };

    // Capture staging buffer (written once on capture, read by worker)
    juce::AudioBuffer<float> captureAudio;
    int captureSampleCount = 0;

    // Crossfaded / combined playback model (audio thread only)
    std::vector<float> curMagL, curMagR;
    std::vector<float> targetMagL, targetMagR;
    std::vector<float> curInstFreq;
    std::vector<float> curInitPhaseL, curInitPhaseR;
    std::vector<int> curNearestPeak;
    std::vector<float> runningPeakPhase;
    std::vector<float> lfoSeed;

    bool hasModel = false;
    bool modelBlending = false;
    int modelBlendPos = 0;
    int modelBlendSamples = 1;

    // 4-frame overlap-add ring + 1 spread-computation work buffer
    std::array<std::vector<std::complex<float>>, 4> olaFrames;
    std::array<int, 4> olaFramePos { 0, 0, 0, 0 };
    std::array<bool, 4> olaFrameActive { false, false, false, false };
    int nextOlaSlot = 0;

    std::vector<std::complex<float>> workBuf;
    int ifftStage = 0;
    int ifftButterflyIdx = 0;
    bool workInProgress = false;
    bool workReadyToCommit = false;
    int hopCounter = 0;
    double butterAccum = 0.0;
    double butterPerSample = 26.0;
    double lfoTimeSec = 0.0;

    double movementParam = 0.25;
    double swellInMsParam = 600.0;
    double changeTimeMsParam = 500.0;
    double releaseTimeMsParam = 3000.0;
    double decaySecondsParam = 20.0;
    bool isInfiniteParam = true;
    double decayMult = 1.0;
    double perSampleDecay = 1.0;

    SmoothedParam outputEnv;
};

} // namespace aurora::dsp
