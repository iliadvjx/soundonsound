#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aurora::control
{

// Handles footswitch debouncing (~30 ms), one-switch short-tap / 800 ms hold,
// release hold 2 s -> Panic, and tap tempo calculation.
class FootswitchGestures
{
public:
    enum class Gesture
    {
        None = 0,
        CaptureAtTimestamp,  // Uses stored press sample position for one-switch mode
        Release,
        Panic
    };

    void prepare (double sampleRate) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        debounceSamples = static_cast<int64_t> (std::llround (0.030 * sr));       // 30 ms debounce
        oneSwitchHoldSamples = static_cast<int64_t> (std::llround (0.800 * sr));  // 800 ms hold = Release
        panicHoldSamples = static_cast<int64_t> (std::llround (2.000 * sr));      // 2 s hold = Panic
        reset();
    }

    void reset() noexcept
    {
        lastPressSample.fill (-1000000);
        captureDown = false;
        captureDownSample = 0;
        captureHoldFired = false;
        releaseDown = false;
        releaseDownSample = 0;
        releasePanicFired = false;
        lastTapSample = -1;
        tapHistoryCount = 0;
        tapIntervals.fill (0.0);
    }

    bool passDebounce (int switchId, int64_t currentSample) noexcept
    {
        if (switchId < 0 || switchId >= static_cast<int> (lastPressSample.size()))
            return true;
        const auto idx = static_cast<size_t> (switchId);
        if (currentSample - lastPressSample[idx] < debounceSamples)
            return false;
        lastPressSample[idx] = currentSample;
        return true;
    }

    // Track Release switch press/release for 2-second Panic hold
    void onReleaseSwitch (bool isDown, int64_t currentSample) noexcept
    {
        if (isDown && ! releaseDown)
        {
            releaseDown = true;
            releaseDownSample = currentSample;
            releasePanicFired = false;
        }
        else if (! isDown)
        {
            releaseDown = false;
            releasePanicFired = false;
        }
    }

    // Track Capture switch in One-Switch Mode:
    // Short tap (< 800 ms) fires Capture ON RELEASE using press timestamp.
    // Hold >= 800 ms fires Release immediately once threshold is crossed.
    Gesture onOneSwitchCapture (bool isDown, int64_t currentSample, int64_t& outPressTimestamp) noexcept
    {
        if (isDown && ! captureDown)
        {
            captureDown = true;
            captureDownSample = currentSample;
            captureHoldFired = false;
            return Gesture::None;
        }

        if (! isDown && captureDown)
        {
            captureDown = false;
            if (! captureHoldFired)
            {
                outPressTimestamp = captureDownSample;
                return Gesture::CaptureAtTimestamp;
            }
            captureHoldFired = false;
        }
        return Gesture::None;
    }

    // Call once per sample/sub-block to catch long-press holds while switch is held down.
    Gesture tick (int64_t currentSample, bool oneSwitchMode) noexcept
    {
        if (releaseDown && ! releasePanicFired && (currentSample - releaseDownSample >= panicHoldSamples))
        {
            releasePanicFired = true;
            return Gesture::Panic;
        }

        if (oneSwitchMode && captureDown && ! captureHoldFired && (currentSample - captureDownSample >= oneSwitchHoldSamples))
        {
            captureHoldFired = true;
            return Gesture::Release;
        }

        return Gesture::None;
    }

    // Returns new echo delay time in ms if valid tap sequence, else -1.0
    double registerTap (int64_t currentSample) noexcept
    {
        if (lastTapSample < 0)
        {
            lastTapSample = currentSample;
            tapHistoryCount = 0;
            return -1.0;
        }

        const double intervalMs = (static_cast<double> (currentSample - lastTapSample) / sr) * 1000.0;
        lastTapSample = currentSample;

        // Reset tap sequence if gap > 2.2 seconds or < 50 ms
        if (intervalMs > 2200.0 || intervalMs < 50.0)
        {
            tapHistoryCount = 0;
            return -1.0;
        }

        if (tapHistoryCount < static_cast<int> (tapIntervals.size()))
        {
            tapIntervals[static_cast<size_t> (tapHistoryCount)] = intervalMs;
            ++tapHistoryCount;
        }
        else
        {
            for (size_t i = 0; i + 1 < tapIntervals.size(); ++i)
                tapIntervals[i] = tapIntervals[i + 1];
            tapIntervals.back() = intervalMs;
        }

        double sum = 0.0;
        for (int i = 0; i < tapHistoryCount; ++i)
            sum += tapIntervals[static_cast<size_t> (i)];
        return std::clamp (sum / static_cast<double> (tapHistoryCount), 50.0, 2000.0);
    }

private:
    double sr = 48000.0;
    int64_t debounceSamples = 1440;
    int64_t oneSwitchHoldSamples = 38400;
    int64_t panicHoldSamples = 96000;

    std::array<int64_t, 16> lastPressSample {};
    bool captureDown = false;
    int64_t captureDownSample = 0;
    bool captureHoldFired = false;

    bool releaseDown = false;
    int64_t releaseDownSample = 0;
    bool releasePanicFired = false;

    int64_t lastTapSample = -1;
    int tapHistoryCount = 0;
    std::array<double, 4> tapIntervals {};
};

} // namespace aurora::control
