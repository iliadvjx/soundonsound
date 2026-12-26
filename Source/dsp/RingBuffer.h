#pragma once

#include "DspCommon.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace aurora::dsp
{

// Preallocated 12-second stereo capture ring buffer.
// Always records the conditioned guitar input (never plugin output).
class CaptureRingBuffer
{
public:
    static constexpr double kMaxSeconds = 12.0;

    void prepare (double sampleRate)
    {
        sr = std::max (1000.0, sampleRate);
        capacity = std::max (4096, static_cast<int> (std::ceil (kMaxSeconds * sr)));
        buffer.setSize (2, capacity, false, true, false);
        reset();
    }

    void reset() noexcept
    {
        buffer.clear();
        writePos = 0;
        totalWritten = 0;
    }

    void pushStereo (double l, double r) noexcept
    {
        if (capacity <= 0)
            return;

        buffer.setSample (0, writePos, static_cast<float> (sanitize (l)));
        buffer.setSample (1, writePos, static_cast<float> (sanitize (r)));
        ++writePos;
        if (writePos >= capacity)
            writePos = 0;
        if (totalWritten < static_cast<int64_t> (capacity))
            ++totalWritten;
    }

    int getCapacity() const noexcept { return capacity; }
    int getAvailableSamples() const noexcept { return static_cast<int> (totalWritten); }
    int getWritePos() const noexcept { return writePos; }
    double getSampleRate() const noexcept { return sr; }

    // Read sample at `samplesAgo` samples behind current write cursor (0 = most recent pushed sample).
    void readAgo (int samplesAgo, float& outL, float& outR) const noexcept
    {
        if (capacity <= 0 || samplesAgo < 0 || samplesAgo >= totalWritten)
        {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }
        int idx = writePos - 1 - samplesAgo;
        while (idx < 0)
            idx += capacity;
        outL = buffer.getSample (0, idx);
        outR = buffer.getSample (1, idx);
    }

    // Copy a chronological window of length `count`, ending `endSamplesAgo` samples before now.
    // Returns number of samples actually copied (zero-pads start if history is shorter).
    int copyWindow (float* dstL, float* dstR, int endSamplesAgo, int count) const noexcept
    {
        if (capacity <= 0 || count <= 0 || dstL == nullptr || dstR == nullptr)
            return 0;

        const int clampedEndAgo = std::max (0, endSamplesAgo);
        const int startAgo = clampedEndAgo + count - 1;
        int copied = 0;

        const float* srcL = buffer.getReadPointer (0);
        const float* srcR = buffer.getReadPointer (1);

        for (int i = 0; i < count; ++i)
        {
            const int ago = startAgo - i;
            if (ago >= 0 && ago < totalWritten)
            {
                int idx = writePos - 1 - ago;
                while (idx < 0)
                    idx += capacity;
                dstL[i] = srcL[idx];
                dstR[i] = srcR[idx];
                ++copied;
            }
            else
            {
                dstL[i] = 0.0f;
                dstR[i] = 0.0f;
            }
        }
        return copied;
    }

    // Compute peak amplitude in the most recent `windowSamples` samples.
    double getRecentPeak (int windowSamples) const noexcept
    {
        const int n = std::min (windowSamples, static_cast<int> (totalWritten));
        if (n <= 0 || capacity <= 0)
            return 0.0;

        const float* srcL = buffer.getReadPointer (0);
        const float* srcR = buffer.getReadPointer (1);
        double peak = 0.0;

        for (int i = 0; i < n; ++i)
        {
            int idx = writePos - 1 - i;
            if (idx < 0)
                idx += capacity;
            const double p = std::max (std::abs (static_cast<double> (srcL[idx])),
                                       std::abs (static_cast<double> (srcR[idx])));
            if (p > peak)
                peak = p;
        }
        return peak;
    }

private:
    double sr = 48000.0;
    int capacity = 0;
    int writePos = 0;
    int64_t totalWritten = 0;
    juce::AudioBuffer<float> buffer;
};

} // namespace aurora::dsp
