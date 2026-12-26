#pragma once

#include "DspCommon.h"

namespace aurora::dsp
{

// Gentle, smooth soft-knee optical-style guitar compressor with auto make-up
class SoftCompressor
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        amountSmooth.prepare (sr, 20.0, 0.3);
        attackCoeff = std::exp (-1.0 / (0.012 * sr));   // ~12 ms attack
        releaseCoeff = std::exp (-1.0 / (0.140 * sr));  // ~140 ms smooth release
        env = 0.0;
    }

    void reset() noexcept
    {
        env = 0.0;
    }

    void setAmount (double amount01) noexcept
    {
        amountSmooth.setTarget (std::clamp (amount01, 0.0, 1.0));
    }

    void processStereo (double& l, double& r) noexcept
    {
        const double amt = amountSmooth.next();
        if (amt <= 1.0e-5)
        {
            env *= releaseCoeff;
            return;
        }

        const double detector = std::max (std::abs (l), std::abs (r));
        const double coeff = (detector > env) ? attackCoeff : releaseCoeff;
        env = coeff * env + (1.0 - coeff) * detector;

        const double envDb = gainToDb (env);

        // Soft knee threshold from -8 dB (subtle) down to -32 dB (lush sustain)
        const double thresholdDb = -8.0 - 24.0 * amt;
        const double ratio = 1.0 + 3.5 * amt;   // 1:1 to 4.5:1
        const double kneeDb = 10.0;

        double grDb = 0.0;
        const double diff = envDb - thresholdDb;
        if (diff > -0.5 * kneeDb)
        {
            if (diff < 0.5 * kneeDb)
            {
                const double x = diff + 0.5 * kneeDb;
                grDb = ((1.0 / ratio) - 1.0) * (x * x) / (2.0 * kneeDb);
            }
            else
            {
                grDb = ((1.0 / ratio) - 1.0) * diff;
            }
        }

        // Gentle auto make-up gain tuned for guitar dynamics
        const double makeupDb = (0.5 * (1.0 - 1.0 / ratio) * (-thresholdDb - 10.0)) * 0.55;
        const double gain = dbToGain (grDb + std::max (0.0, makeupDb));

        l *= gain;
        r *= gain;
    }

private:
    double sr = 48000.0;
    double attackCoeff = 0.998;
    double releaseCoeff = 0.9998;
    double env = 0.0;
    SmoothedParam amountSmooth;
};

} // namespace aurora::dsp
