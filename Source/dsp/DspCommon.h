#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

#include <juce_core/juce_core.h>

namespace aurora::dsp
{

inline constexpr double kPi = 3.1415926535897932384626433832795;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr int kMaxLayers = 4;
inline constexpr int kMaxScratchBlock = 4096;

inline double dbToGain (double dB) noexcept
{
    if (dB <= -100.0)
        return 0.0;
    return std::pow (10.0, dB * 0.05);
}

inline double gainToDb (double g) noexcept
{
    if (g <= 1.0e-5)
        return -100.0;
    return 20.0 * std::log10 (g);
}

inline double sanitize (double x) noexcept
{
    return std::isfinite (x) ? x : 0.0;
}

inline float sanitize (float x) noexcept
{
    return std::isfinite (x) ? x : 0.0f;
}

inline bool isFiniteSample (double x) noexcept
{
    return std::isfinite (x);
}

inline bool isFiniteSample (float x) noexcept
{
    return std::isfinite (x);
}

// Fast smooth parameter value in double precision with guaranteed minimum ramp
struct SmoothedParam
{
    double current = 0.0;
    double target = 0.0;
    double step = 0.0;
    int remaining = 0;
    double sampleRate = 48000.0;
    double rampMs = 15.0;

    void prepare (double sr, double defaultRampMs = 15.0, double initialValue = 0.0) noexcept
    {
        sampleRate = std::max (1000.0, sr);
        rampMs = std::max (10.0, defaultRampMs);
        current = initialValue;
        target = initialValue;
        step = 0.0;
        remaining = 0;
    }

    void reset (double value) noexcept
    {
        current = value;
        target = value;
        step = 0.0;
        remaining = 0;
    }

    void setTarget (double newTarget, double customRampMs = -1.0) noexcept
    {
        if (! std::isfinite (newTarget))
            return;

        if (std::abs (newTarget - target) < 1.0e-12 && remaining == 0)
            return;

        target = newTarget;
        const double ms = (customRampMs > 0.0) ? customRampMs : rampMs;
        const int steps = std::max (1, static_cast<int> (std::llround (ms * 0.001 * sampleRate)));
        remaining = steps;
        step = (target - current) / static_cast<double> (steps);
    }

    double next() noexcept
    {
        if (remaining > 0)
        {
            current += step;
            --remaining;
            if (remaining == 0)
                current = target;
        }
        return current;
    }

    double skip (int numSamples) noexcept
    {
        if (remaining <= 0)
            return current;
        if (numSamples >= remaining)
        {
            current = target;
            remaining = 0;
        }
        else
        {
            current += step * static_cast<double> (numSamples);
            remaining -= numSamples;
        }
        return current;
    }

    bool isSmoothing() const noexcept { return remaining > 0; }
};

// 4-point Hermite cubic interpolation (C1 continuous, low aliasing, smooth fractional delay)
inline double hermite4 (double y0, double y1, double y2, double y3, double frac) noexcept
{
    const double c0 = y1;
    const double c1 = 0.5 * (y2 - y0);
    const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
    const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

// Correlation-compensated crossfade:
// a = 1 - t, b = t, r = clamped correlation in [0, 1]
// out = (a * tail + b * head) / sqrt(a^2 + b^2 + 2*a*b*r)
inline double correlationCrossfade (double tail, double head, double t, double corrClamped01) noexcept
{
    const double tc = std::clamp (t, 0.0, 1.0);
    const double a = 1.0 - tc;
    const double b = tc;
    const double r = std::clamp (corrClamped01, 0.0, 1.0);
    const double denom = std::sqrt (std::max (1.0e-12, a * a + b * b + 2.0 * a * b * r));
    return (a * tail + b * head) / denom;
}

// Mix law specified in Section 3:
// dryGain = min(1, 2 * (1 - mix))
// wetGain = min(1, 2 * mix)
inline void computeMixLaw (double mix01, double& dryGain, double& wetGain) noexcept
{
    const double m = std::clamp (mix01, 0.0, 1.0);
    dryGain = std::min (1.0, 2.0 * (1.0 - m));
    wetGain = std::min (1.0, 2.0 * m);
}

// Exact lock-free single-producer / single-consumer ring buffer for UI waveform & telemetry
template <typename T, size_t Capacity>
class SpscFifo
{
public:
    static_assert ((Capacity & (Capacity - 1)) == 0, "Capacity must be power of two");

    void reset() noexcept
    {
        writeIndex.store (0, std::memory_order_relaxed);
        readIndex.store (0, std::memory_order_relaxed);
    }

    bool push (const T& item) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);
        const auto r = readIndex.load (std::memory_order_acquire);
        if (w - r >= Capacity)
            return false;
        buffer[w & kMask] = item;
        writeIndex.store (w + 1, std::memory_order_release);
        return true;
    }

    bool pop (T& out) noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);
        const auto w = writeIndex.load (std::memory_order_acquire);
        if (r == w)
            return false;
        out = buffer[r & kMask];
        readIndex.store (r + 1, std::memory_order_release);
        return true;
    }

    size_t size() const noexcept
    {
        return writeIndex.load (std::memory_order_acquire) - readIndex.load (std::memory_order_acquire);
    }

private:
    static constexpr size_t kMask = Capacity - 1;
    std::array<T, Capacity> buffer {};
    std::atomic<size_t> writeIndex { 0 };
    std::atomic<size_t> readIndex { 0 };
};

// Lightweight waveform snapshot shared safely between audio/worker and UI thread
struct WaveformSnapshot
{
    static constexpr int kNumBins = 256;
    std::array<std::atomic<float>, kNumBins> peaks {};
    std::atomic<float> loopStartNorm { 0.0f };
    std::atomic<float> loopEndNorm { 1.0f };
    std::atomic<float> xfadeNorm { 0.1f };
    std::atomic<float> playheadNorm { 0.0f };
    std::atomic<float> sosDecayNorm { 0.0f };
    std::atomic<float> sosSendNorm { 0.0f };
    std::atomic<int> activeLayers { 0 };
    std::atomic<int> engineMode { 1 };
    std::atomic<bool> hasContent { false };
};

} // namespace aurora::dsp
