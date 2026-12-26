#pragma once

#include "DspCommon.h"

namespace aurora::dsp
{

// Zero-latency peak limiter / soft clipper with hard ceiling at -0.3 dBFS
class SafetyLimiter
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        ceiling = dbToGain (-0.3); // ~0.96605
        kneeStart = ceiling * 0.85;
        releaseCoeff = std::exp (-1.0 / (0.065 * sr)); // ~65 ms release
        envGain = 1.0;
    }

    void reset() noexcept
    {
        envGain = 1.0;
    }

    double getCeiling() const noexcept { return ceiling; }

    // Returns true if NaN/Inf was caught and sanitized
    bool processStereo (double& l, double& r) noexcept
    {
        bool hadBad = false;
        if (! std::isfinite (l))
        {
            l = 0.0;
            hadBad = true;
        }
        if (! std::isfinite (r))
        {
            r = 0.0;
            hadBad = true;
        }

        const double peak = std::max (std::abs (l), std::abs (r));
        const double targetGain = (peak > ceiling) ? (ceiling / peak) : 1.0;

        if (targetGain < envGain)
            envGain = targetGain; // Instant attack for zero-latency safety
        else
            envGain = releaseCoeff * envGain + (1.0 - releaseCoeff) * targetGain;

        l *= envGain;
        r *= envGain;

        // Soft knee clip right below ceiling to catch any fast transient cleanly
        l = softLimit (l);
        r = softLimit (r);
        return hadBad;
    }

private:
    double softLimit (double x) const noexcept
    {
        const double ax = std::abs (x);
        if (ax <= kneeStart)
            return x;
        const double sign = (x < 0.0) ? -1.0 : 1.0;
        const double excess = ax - kneeStart;
        const double range = ceiling - kneeStart;
        const double shaped = kneeStart + range * std::tanh (excess / range);
        return sign * std::min (ceiling, shaped);
    }

    double sr = 48000.0;
    double ceiling = 0.9660508789898133;
    double kneeStart = 0.82114;
    double releaseCoeff = 0.9997;
    double envGain = 1.0;
};

} // namespace aurora::dsp
