#pragma once

#include "DspCommon.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace aurora::dsp
{

// Simple Schroeder all-pass diffuser used OUTSIDE the SOS delay feedback loop
// so the stored audio never degrades across passes.
class AllpassDiffuser
{
public:
    void prepare (double sampleRate, double delayMs, double coeff = 0.55)
    {
        g = std::clamp (coeff, -0.85, 0.85);
        const int len = std::max (8, static_cast<int> (std::llround (delayMs * 0.001 * sampleRate)));
        buf.assign (static_cast<size_t> (len), 0.0);
        idx = 0;
    }

    void reset() noexcept
    {
        std::fill (buf.begin(), buf.end(), 0.0);
        idx = 0;
    }

    double processSample (double x) noexcept
    {
        if (buf.empty())
            return x;
        const double d = buf[static_cast<size_t> (idx)];
        const double y = -g * x + d;
        buf[static_cast<size_t> (idx)] = sanitize (x + g * y);
        ++idx;
        if (idx >= static_cast<int> (buf.size()))
            idx = 0;
        return sanitize (y);
    }

private:
    std::vector<double> buf;
    int idx = 0;
    double g = 0.55;
};

// Classic Sound-on-Sound stereo delay engine:
// - 500..4000 ms (default 1500 ms)
// - Feedback derived from T60: g = 10^(-3 * delaySec / T60Sec)
// - Auto-swell on Capture + manual expression pedal send (higher wins)
// - Soft saturation inside loop acts ONLY above -3 dBFS
// - Smear (all-pass diffusion) sits AFTER delay output (outside loop)
// - Dual-head crossfade when changing delay time (no pitch glide)
// - Smooth non-blocking Clear fade-out & zero
class SosDelay
{
public:
    static constexpr double kMinDelayMs = 500.0;
    static constexpr double kMaxDelayMs = 4000.0;

    void prepare (double sampleRate)
    {
        sr = std::max (1000.0, sampleRate);
        maxSamples = static_cast<int> (std::ceil ((kMaxDelayMs + 50.0) * 0.001 * sr));
        delayBuf.setSize (2, maxSamples, false, true, false);

        // Prime-like diffuser lengths in ms for smooth L/R decorrelated smear
        constexpr std::array<double, 4> kDiffMsL { 19.3, 37.7, 61.1, 89.7 };
        constexpr std::array<double, 4> kDiffMsR { 23.9, 41.3, 67.3, 97.1 };
        for (int i = 0; i < 4; ++i)
        {
            diffL[static_cast<size_t> (i)].prepare (sr, kDiffMsL[static_cast<size_t> (i)], 0.58 - 0.05 * i);
            diffR[static_cast<size_t> (i)].prepare (sr, kDiffMsR[static_cast<size_t> (i)], 0.58 - 0.05 * i);
        }

        manualSendSmooth.prepare (sr, 18.0, 0.0);
        smearSmooth.prepare (sr, 25.0, 0.2);
        feedbackSmooth.prepare (sr, 25.0, 0.6);
        clearGainSmooth.prepare (sr, 30.0, 1.0);
        releaseGainSmooth.prepare (sr, 30.0, 1.0);

        headDelayA = 1.5 * sr;
        headDelayB = headDelayA;
        targetDelaySamples = headDelayA;
        xfadeSamples = std::max (1, static_cast<int> (std::llround (0.060 * sr)));
        xfadePos = xfadeSamples; // 100% on head A

        satThresh = dbToGain (-3.0); // ~0.70794578
        decayMeterCoeff = std::exp (-1.0 / (0.35 * sr));
        reset();
    }

    void reset() noexcept
    {
        delayBuf.clear();
        for (int i = 0; i < 4; ++i)
        {
            diffL[static_cast<size_t> (i)].reset();
            diffR[static_cast<size_t> (i)].reset();
        }
        writePos = 0;
        energyPeak = 0.0;
        autoPhase = AutoPhase::Idle;
        autoPos = 0;
        clearPending = false;
        releasingActive = false;
        clearGainSmooth.reset (1.0);
        releaseGainSmooth.reset (1.0);
    }

    void updateParameters (double delayMs, double t60Seconds, bool isInfinite,
                           double send01, double smear01,
                           double swellInMs, double releaseTimeMs) noexcept
    {
        const double clampedMs = std::clamp (delayMs, kMinDelayMs, kMaxDelayMs);
        delaySeconds = clampedMs * 0.001;
        const double desiredSamples = std::clamp (delaySeconds * sr, 1.0, static_cast<double> (maxSamples - 4));

        // Dual-head crossfade without pitch glide
        if (std::abs (desiredSamples - targetDelaySamples) > 2.0)
        {
            if (xfadePos >= xfadeSamples)
            {
                headDelayB = headDelayA;
                headDelayA = desiredSamples;
                xfadePos = 0;
            }
            else
            {
                // Mid-fade: update target head A cleanly
                headDelayA = desiredSamples;
            }
            targetDelaySamples = desiredSamples;
        }

        double g = 1.0;
        if (! isInfinite)
        {
            const double t60 = std::clamp (t60Seconds, 2.0, 120.0);
            g = std::pow (10.0, (-3.0 * delaySeconds) / t60);
            g = std::clamp (g, 0.0, 0.9999);
        }
        feedbackGain = g;
        feedbackSmooth.setTarget (g);

        manualSendSmooth.setTarget (std::clamp (send01, 0.0, 1.0), 15.0);
        smearSmooth.setTarget (std::clamp (smear01, 0.0, 1.0), 25.0);
        swellInSamples = std::max (1, static_cast<int> (std::llround (std::clamp (swellInMs, 10.0, 5000.0) * 0.001 * sr)));
        releaseMs = std::clamp (releaseTimeMs, 20.0, 15000.0);
    }

    void triggerAutoSwell() noexcept
    {
        // If we were releasing/clearing, bring output back cleanly for new swell
        releasingActive = false;
        releaseGainSmooth.setTarget (1.0, 20.0);
        autoPhase = AutoPhase::RampUp;
        autoPos = 0;
    }

    void triggerRelease() noexcept
    {
        autoPhase = AutoPhase::Idle;
        autoPos = 0;
        releasingActive = true;
        releaseGainSmooth.setTarget (0.0, releaseMs);
    }

    void triggerFastClear (double fadeMs = 45.0) noexcept
    {
        autoPhase = AutoPhase::Idle;
        autoPos = 0;
        releasingActive = false;
        clearPending = true;
        clearGainSmooth.setTarget (0.0, std::max (10.0, fadeMs));
    }

    bool isReleasingFinished() const noexcept
    {
        return releasingActive && ! releaseGainSmooth.isSmoothing() && releaseGainSmooth.current <= 1.0e-5;
    }

    bool hasSignal() const noexcept { return energyPeak > 1.0e-4 || autoPhase != AutoPhase::Idle; }
    double getEnergyNorm() const noexcept { return std::clamp (energyPeak, 0.0, 1.0); }
    double getPlayheadNorm() const noexcept
    {
        const double d = std::max (1.0, targetDelaySamples);
        return std::fmod (static_cast<double> (writePos), d) / d;
    }
    double getCurrentSend() const noexcept { return lastEffectiveSend; }

    void processStereo (double inL, double inR, double& outL, double& outR) noexcept
    {
        // Complete clear or release silently once fade reaches zero
        const double relGain = releaseGainSmooth.next();
        const double clrGain = clearGainSmooth.next();

        if ((clearPending && ! clearGainSmooth.isSmoothing() && clrGain <= 1.0e-5)
            || (releasingActive && ! releaseGainSmooth.isSmoothing() && relGain <= 1.0e-5))
        {
            clearDelayMemory();
            clearPending = false;
            releasingActive = false;
            clearGainSmooth.reset (1.0);
            releaseGainSmooth.reset (1.0);
            outL = 0.0;
            outR = 0.0;
            return;
        }

        const double manualSend = manualSendSmooth.next();
        const double autoSend = advanceAutoSwell();
        const double send = std::max (manualSend, autoSend);
        lastEffectiveSend = send;

        // Read from delay line with dual-head crossfade
        double delayedL = 0.0;
        double delayedR = 0.0;
        readDualHead (delayedL, delayedR);

        // Transparent soft saturation inside the loop ONLY above -3 dBFS
        const double fb = feedbackSmooth.next();
        const double loopL = softSatAboveThresh (delayedL * fb);
        const double loopR = softSatAboveThresh (delayedR * fb);

        const double writeL = sanitize (inL * send + loopL);
        const double writeR = sanitize (inR * send + loopR);

        delayBuf.setSample (0, writePos, static_cast<float> (writeL));
        delayBuf.setSample (1, writePos, static_cast<float> (writeR));

        ++writePos;
        if (writePos >= maxSamples)
            writePos = 0;

        // Update envelope peak tracker for UI decay indicator
        const double instPeak = std::max (std::abs (delayedL), std::abs (delayedR));
        if (instPeak > energyPeak)
            energyPeak = instPeak;
        else
            energyPeak *= decayMeterCoeff;

        // Post-loop smear (outside feedback path so stored audio stays clean)
        const double smear = smearSmooth.next();
        double diffOutL = delayedL;
        double diffOutR = delayedR;
        if (smear > 1.0e-4)
        {
            double sL = delayedL;
            double sR = delayedR;
            for (int i = 0; i < 4; ++i)
            {
                sL = diffL[static_cast<size_t> (i)].processSample (sL);
                sR = diffR[static_cast<size_t> (i)].processSample (sR);
            }
            diffOutL = delayedL * (1.0 - smear) + sL * smear;
            diffOutR = delayedR * (1.0 - smear) + sR * smear;
        }

        const double totalGain = relGain * clrGain;
        outL = sanitize (diffOutL * totalGain);
        outR = sanitize (diffOutR * totalGain);
    }

    // Helper for deterministic offline tests: snap smoothed controls to their targets
    void snapSmoothingToTargets() noexcept
    {
        manualSendSmooth.reset (manualSendSmooth.target);
        smearSmooth.reset (smearSmooth.target);
        feedbackSmooth.reset (feedbackSmooth.target);
    }

    // Direct helper for T60 testing and inspection
    static double computeFeedbackGain (double delaySec, double t60Sec) noexcept
    {
        return std::clamp (std::pow (10.0, (-3.0 * delaySec) / std::max (0.1, t60Sec)), 0.0, 1.0);
    }

private:
    enum class AutoPhase { Idle, RampUp, Hold, RampDown };

    double advanceAutoSwell() noexcept
    {
        if (autoPhase == AutoPhase::Idle)
            return 0.0;

        const int holdSamples = std::max (1, static_cast<int> (std::llround (targetDelaySamples)));

        switch (autoPhase)
        {
            case AutoPhase::RampUp:
            {
                const double t = static_cast<double> (autoPos) / static_cast<double> (swellInSamples);
                ++autoPos;
                if (autoPos >= swellInSamples)
                {
                    autoPhase = AutoPhase::Hold;
                    autoPos = 0;
                }
                // Equal-power-feel smooth S-curve swell
                return 0.5 - 0.5 * std::cos (kPi * std::clamp (t, 0.0, 1.0));
            }
            case AutoPhase::Hold:
            {
                ++autoPos;
                if (autoPos >= holdSamples)
                {
                    autoPhase = AutoPhase::RampDown;
                    autoPos = 0;
                }
                return 1.0;
            }
            case AutoPhase::RampDown:
            {
                const double t = static_cast<double> (autoPos) / static_cast<double> (swellInSamples);
                ++autoPos;
                if (autoPos >= swellInSamples)
                {
                    autoPhase = AutoPhase::Idle;
                    autoPos = 0;
                }
                return 0.5 + 0.5 * std::cos (kPi * std::clamp (t, 0.0, 1.0));
            }
            case AutoPhase::Idle:
            default:
                return 0.0;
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
            readFromHead (headDelayA, outL, outR);
            return;
        }

        double aL = 0.0, aR = 0.0;
        double bL = 0.0, bR = 0.0;
        readFromHead (headDelayA, aL, aR);
        readFromHead (headDelayB, bL, bR);

        const double t = static_cast<double> (xfadePos) / static_cast<double> (xfadeSamples);
        // Smooth cosine crossfade from old head B -> new head A
        const double wA = std::sin (0.5 * kPi * t);
        const double wB = std::cos (0.5 * kPi * t);
        outL = bL * wB + aL * wA;
        outR = bR * wB + aR * wA;
        ++xfadePos;
    }

    double softSatAboveThresh (double x) const noexcept
    {
        const double ax = std::abs (x);
        if (ax <= satThresh)
            return x;
        const double sign = (x < 0.0) ? -1.0 : 1.0;
        const double headroom = 1.0 - satThresh;
        const double excess = ax - satThresh;
        return sign * (satThresh + headroom * std::tanh (excess / headroom));
    }

    void clearDelayMemory() noexcept
    {
        delayBuf.clear();
        for (int i = 0; i < 4; ++i)
        {
            diffL[static_cast<size_t> (i)].reset();
            diffR[static_cast<size_t> (i)].reset();
        }
        energyPeak = 0.0;
    }

    double sr = 48000.0;
    int maxSamples = 194400;
    int writePos = 0;

    juce::AudioBuffer<float> delayBuf;
    std::array<AllpassDiffuser, 4> diffL;
    std::array<AllpassDiffuser, 4> diffR;

    double headDelayA = 72000.0;
    double headDelayB = 72000.0;
    double targetDelaySamples = 72000.0;
    int xfadeSamples = 2880;
    int xfadePos = 2880;

    double delaySeconds = 1.5;
    double feedbackGain = 0.6;
    double satThresh = 0.70794578;
    double energyPeak = 0.0;
    double decayMeterCoeff = 0.99992;
    double lastEffectiveSend = 0.0;

    AutoPhase autoPhase = AutoPhase::Idle;
    int autoPos = 0;
    int swellInSamples = 28800;
    double releaseMs = 3000.0;
    bool clearPending = false;
    bool releasingActive = false;

    SmoothedParam manualSendSmooth;
    SmoothedParam smearSmooth;
    SmoothedParam feedbackSmooth;
    SmoothedParam clearGainSmooth;
    SmoothedParam releaseGainSmooth;
};

} // namespace aurora::dsp
