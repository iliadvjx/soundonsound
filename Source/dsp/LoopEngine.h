#pragma once

#include "DspCommon.h"
#include "RingBuffer.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

namespace aurora::dsp
{

// HOLD Engine A: "Loop" (natural tone)
// - Up to 4 active layers + 4 retiring slots for click-free Replace / Undo / Release
// - Normalized cross-correlation loop-point search (+/-50 ms) on a lock-free worker thread
// - Correlation-compensated crossfade formula
// - 4-point Hermite interpolation for fractional read positions
// - Exact 1.0 multiplier in Infinite mode (zero drift)
class LoopEngine : private juce::Thread
{
public:
    static constexpr double kMaxLoopSeconds = 8.0;
    static constexpr double kSearchMarginSec = 0.055; // +/-50 ms + small margin
    static constexpr int kPoolSize = 8;

    LoopEngine();
    ~LoopEngine() override;

    void prepare (double sampleRate);
    void reset() noexcept;

    void setParameters (double xfadeMs, double swellInMs, double changeTimeMs,
                        double releaseTimeMs, double decaySeconds, bool isInfinite) noexcept;

    // Called from audio thread when a capture window is finalized from CaptureRingBuffer.
    // `layerMode`: true adds a layer (up to kMaxLayers); false replaces existing active layers.
    bool startCaptureFromRing (const CaptureRingBuffer& ring, int endSamplesAgo, int loopLengthSamples,
                               bool layerMode, bool isMomentary) noexcept;

    // Undo the most recently added active layer (fades it out smoothly).
    bool undoLastLayer() noexcept;

    // Smoothly release all active layers over releaseTimeMs.
    void triggerRelease() noexcept;

    // Fast panic fade + clear (default 50 ms).
    void triggerPanic (double fadeMs = 50.0) noexcept;

    // Returns true once all slots are silent.
    bool isIdle() const noexcept;
    int getActiveLayerCount() const noexcept { return activeLayerCount; }
    bool hasAnySounding() const noexcept { return anySounding; }

    void processStereo (double& outL, double& outR) noexcept;

    // Publish visual snapshot to UI atomics (safe to call from audio or timer)
    void updateWaveformSnapshot (WaveformSnapshot& snap) const noexcept;

    // Test/offline helper: wait until worker thread completes pending correlation searches
    void waitForWorker (int timeoutMs = 2000);

private:
    struct LoopSlot
    {
        juce::AudioBuffer<float> buffer;
        int totalSamples = 0;        // Stored samples including +/- search margins
        int marginSamples = 0;

        // Current active loop bounds in buffer coordinates
        double loopStart = 0.0;
        double loopEnd = 0.0;
        double currentCorr = 0.5;

        // Refined bounds published lock-free by worker thread
        std::atomic<bool> searchRequested { false };
        std::atomic<bool> refinedReady { false };
        std::atomic<double> refinedStart { 0.0 };
        std::atomic<double> refinedEnd { 0.0 };
        std::atomic<double> refinedCorr { 0.5 };
        std::atomic<int> searchLength { 0 };
        std::atomic<int> searchMargin { 0 };
        std::atomic<int> searchTotalSamples { 0 };

        // Playback state (audio thread only)
        bool inUse = false;
        bool isActiveLayer = false;
        int64_t layerOrder = 0;
        double playPos = 0.0;
        double decayMult = 1.0;

        // Smooth transition when swapping in worker-refined loop bounds
        bool hasRefinedPending = false;
        double altPlayPos = 0.0;
        double altStart = 0.0;
        double altEnd = 0.0;
        double altCorr = 0.5;
        int refineFadePos = 0;
        int refineFadeLen = 1;

        SmoothedParam envGain;
        SmoothedParam layerCompGain;

        void reset() noexcept
        {
            inUse = false;
            isActiveLayer = false;
            layerOrder = 0;
            playPos = 0.0;
            decayMult = 1.0;
            hasRefinedPending = false;
            refineFadePos = 0;
            searchRequested.store (false, std::memory_order_release);
            refinedReady.store (false, std::memory_order_release);
            envGain.reset (0.0);
            layerCompGain.reset (1.0);
        }
    };

    void run() override;
    void performCrossCorrelation (LoopSlot& slot);
    double readSlotSample (const LoopSlot& slot, int ch, double pos) const noexcept;
    void renderSlotAtBounds (const LoopSlot& slot, double pos, double lStart, double lEnd,
                             double corr, double xfadeSamples, double& outL, double& outR) const noexcept;
    int findFreeSlot() noexcept;
    void updateLayerCompensation (double rampMs = 45.0) noexcept;

    double sr = 48000.0;
    int maxStoredSamples = 0;
    int maxMarginSamples = 0;

    std::array<LoopSlot, kPoolSize> slots;
    std::atomic<bool> workerHasWork { false };
    std::atomic<bool> shuttingDown { false };

    double xfadeMsParam = 250.0;
    double swellInMsParam = 600.0;
    double changeTimeMsParam = 500.0;
    double releaseTimeMsParam = 3000.0;
    double decaySecondsParam = 20.0;
    bool isInfiniteParam = true;
    double perSampleDecay = 1.0;

    int64_t nextLayerOrder = 1;
    int activeLayerCount = 0;
    int primarySlotIndex = -1;
    bool anySounding = false;
};

} // namespace aurora::dsp
