#pragma once

#include "DspCommon.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

namespace aurora::dsp
{

// Mild warm soft saturation with 2x minimum-phase polyphase IIR oversampling.
// Fully bypassed at 0%. Internal state kept in double precision.
class WarmBoost
{
public:
    WarmBoost()
        : oversampler (2, 1, juce::dsp::Oversampling<double>::filterHalfBandPolyphaseIIR, true, false)
    {
    }

    void prepare (double sampleRate, int maxBlockSize)
    {
        sr = std::max (1000.0, sampleRate);
        preparedBlockSize = std::clamp (maxBlockSize, 64, kMaxScratchBlock);
        oversampler.reset();
        oversampler.initProcessing (static_cast<size_t> (preparedBlockSize));
        scratch.setSize (2, preparedBlockSize, false, true, false);
        amountSmooth.prepare (sr, 20.0, 0.0);
        wasActive = false;
    }

    void reset() noexcept
    {
        oversampler.reset();
        wasActive = false;
    }

    void setAmount (double amount01) noexcept
    {
        amountSmooth.setTarget (std::clamp (amount01, 0.0, 1.0));
    }

    void processBlock (double* left, double* right, int numSamples) noexcept
    {
        if (numSamples <= 0)
            return;

        if (! amountSmooth.isSmoothing() && amountSmooth.target <= 1.0e-5)
        {
            if (wasActive)
            {
                oversampler.reset();
                wasActive = false;
            }
            return;
        }

        wasActive = true;

        int offset = 0;
        while (offset < numSamples)
        {
            const int chunk = std::min (preparedBlockSize, numSamples - offset);
            double* dstL = scratch.getWritePointer (0);
            double* dstR = scratch.getWritePointer (1);

            std::copy_n (left + offset, chunk, dstL);
            std::copy_n (right + offset, chunk, dstR);

            // Store per-sample drive so changes within the block stay smooth
            double* channels[2] = { dstL, dstR };
            juce::dsp::AudioBlock<double> block (channels, 2, static_cast<size_t> (chunk));
            auto osBlock = oversampler.processSamplesUp (block);

            const auto osSamples = osBlock.getNumSamples();
            const double startAmt = amountSmooth.current;
            const double endAmt = amountSmooth.skip (chunk);
            const double invDenom = (osSamples > 1) ? 1.0 / static_cast<double> (osSamples - 1) : 0.0;

            double* osL = osBlock.getChannelPointer (0);
            double* osR = osBlock.getChannelPointer (1);

            for (size_t i = 0; i < osSamples; ++i)
            {
                const double amt = startAmt + (endAmt - startAmt) * (static_cast<double> (i) * invDenom);
                const double drive = 1.0 + 3.2 * amt;
                const double norm = 1.0 / std::tanh (drive);
                // Slight even-harmonic warmth blend
                const double bias = 0.04 * amt;

                auto saturate = [drive, norm, bias, amt] (double x) noexcept -> double
                {
                    const double driven = (x + bias) * drive;
                    const double wet = (std::tanh (driven) - std::tanh (bias * drive)) * norm;
                    const double makeup = 1.0 + 0.18 * amt;
                    return (x * (1.0 - amt) + wet * amt) * makeup;
                };

                osL[i] = sanitize (saturate (osL[i]));
                osR[i] = sanitize (saturate (osR[i]));
            }

            oversampler.processSamplesDown (block);

            std::copy_n (dstL, chunk, left + offset);
            std::copy_n (dstR, chunk, right + offset);

            offset += chunk;
        }
    }

private:
    double sr = 48000.0;
    int preparedBlockSize = 512;
    bool wasActive = false;
    SmoothedParam amountSmooth;
    juce::dsp::Oversampling<double> oversampler;
    juce::AudioBuffer<double> scratch;
};

} // namespace aurora::dsp
