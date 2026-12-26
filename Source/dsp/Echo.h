#pragma once

#include "DspCommon.h"
#include "Filters.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace aurora::dsp
{

// Separate Live Echo engine:
// - 50..2000 ms (default 370 ms)
// - Feedback 0..90% (default 35%)
// - Repeat level 0..100% (default 25%)
// - HPF 120 Hz & adjustable LPF (1..12 kHz, default 4.5 kHz) inside the loop
// - Soft bypass: turning echo off lets existing repeats ring out
// - Dual-head crossfade when delay time changes (no pitch jump)
class LiveEcho
{
public:
    static constexpr double kMinDelayMs = 50.0;
    static constexpr double kMaxDelayMs = 2000.0;

    void prepare (double sampleRate)
    {
        sr = std::max (1000.0, sampleRate);
        maxSamples = static_cast<int> (std::ceil ((kMaxDelayMs + 50.0) * 0.001 * sr));
        delayBuf.setSize (2, maxSamples, false, true, false);

        inputSendSmooth.prepare (sr, 18.0, 1.0);
        feedbackSmooth.prepare (sr, 20.0, 0.35);
        levelSmooth.prepare (sr, 18.0, 0.25);

        headA = 0.370 * sr;
        headB = headA;
        targetDelaySamples = headA;
        xfadeSamples = std::max (1, static_cast<int> (std::llround (0.045 * sr)));
        xfadePos = xfadeSamples;

        lastToneHz = -1.0;
        reset();
        updateFilters (4500.0);
    }

    void reset() noexcept
    {
        delayBuf.clear();
        writePos = 0;
        for (int c = 0; c < 2; ++c)
        {
            hpf[c].reset();
            lpf[c].reset();
        }
    }

    void updateParameters (bool enabled, double delayMs, double feedbackPct, double levelPct, double toneHz) noexcept
    {
        inputSendSmooth.setTarget (enabled ? 1.0 : 0.0, 15.0);
        feedbackSmooth.setTarget (std::clamp (feedbackPct * 0.01, 0.0, 0.90), 20.0);
        levelSmooth.setTarget (std::clamp (levelPct * 0.01, 0.0, 1.0), 18.0);

        const double clampedMs = std::clamp (delayMs, kMinDelayMs, kMaxDelayMs);
        const double desired = std::clamp (clampedMs * 0.001 * sr, 1.0, static_cast<double> (maxSamples - 4));
        if (std::abs (desired - targetDelaySamples) > 1.0)
        {
            if (xfadePos >= xfadeSamples)
            {
                headB = headA;
                headA = desired;
                xfadePos = 0;
            }
            else
            {
                headA = desired;
            }
            targetDelaySamples = desired;
        }

        if (std::abs (toneHz - lastToneHz) > 5.0)
            updateFilters (toneHz);
    }

    void processStereo (double inL, double inR, double& outL, double& outR) noexcept
    {
        double readL = 0.0;
        double readR = 0.0;
        readDualHead (readL, readR);

        // Band-limited feedback loop (120 Hz HPF + adjustable LPF)
        const double fbL = lpf[0].processSample (hpf[0].processSample (readL));
        const double fbR = lpf[1].processSample (hpf[1].processSample (readR));

        const double send = inputSendSmooth.next();
        const double fb = feedbackSmooth.next();
        const double lvl = levelSmooth.next();

        const double wL = sanitize (inL * send + fbL * fb);
        const double wR = sanitize (inR * send + fbR * fb);

        delayBuf.setSample (0, writePos, static_cast<float> (wL));
        delayBuf.setSample (1, writePos, static_cast<float> (wR));

        ++writePos;
        if (writePos >= maxSamples)
            writePos = 0;

        outL = sanitize (readL * lvl);
        outR = sanitize (readR * lvl);
    }

private:
    void updateFilters (double toneHz) noexcept
    {
        lastToneHz = toneHz;
        const double clampedLpf = std::clamp (toneHz, 1000.0, 12000.0);
        for (int c = 0; c < 2; ++c)
        {
            hpf[c].setHighPass (sr, 120.0, 0.7071);
            lpf[c].setLowPass (sr, clampedLpf, 0.7071);
        }
    }

    void readFromHead (double delaySamples, double& outL, double& outR) const noexcept
    {
        double readPos = static_cast<double> (writePos) - delaySamples;
        while (readPos < 0.0)
            readPos += static_cast<double> (maxSamples);

        const int i1 = static_cast<int> (readPos) % maxSamples;
        const int i0 = (i1 - 1 + maxSamples) % maxSamples;
        const int i2 = (i1 + 1) % maxSamples;
        const int i3 = (i1 + 2) % maxSamples;
        const double frac = readPos - std::floor (readPos);

        const float* pL = delayBuf.getReadPointer (0);
        const float* pR = delayBuf.getReadPointer (1);

        outL = hermite4 (pL[i0], pL[i1], pL[i2], pL[i3], frac);
        outR = hermite4 (pR[i0], pR[i1], pR[i2], pR[i3], frac);
    }

    void readDualHead (double& outL, double& outR) noexcept
    {
        if (xfadePos >= xfadeSamples)
        {
            readFromHead (headA, outL, outR);
            return;
        }
        double aL = 0.0, aR = 0.0;
        double bL = 0.0, bR = 0.0;
        readFromHead (headA, aL, aR);
        readFromHead (headB, bL, bR);

        const double t = static_cast<double> (xfadePos) / static_cast<double> (xfadeSamples);
        const double wA = std::sin (0.5 * kPi * t);
        const double wB = std::cos (0.5 * kPi * t);
        outL = bL * wB + aL * wA;
        outR = bR * wB + aR * wA;
        ++xfadePos;
    }

    double sr = 48000.0;
    int maxSamples = 98400;
    int writePos = 0;

    juce::AudioBuffer<float> delayBuf;
    Biquad hpf[2];
    Biquad lpf[2];
    double lastToneHz = -1.0;

    double headA = 17760.0;
    double headB = 17760.0;
    double targetDelaySamples = 17760.0;
    int xfadeSamples = 2160;
    int xfadePos = 2160;

    SmoothedParam inputSendSmooth;
    SmoothedParam feedbackSmooth;
    SmoothedParam levelSmooth;
};

} // namespace aurora::dsp
