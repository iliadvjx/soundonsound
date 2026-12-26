#pragma once

#include "DspCommon.h"

namespace aurora::dsp
{

// Fast/slow RMS onset detector for guitar pick attacks.
// Uses -55 dBFS floor to reject silence and noise.
class OnsetDetector
{
public:
    static constexpr double kSilenceThresholdDb = -55.0;

    void prepare (double sampleRate) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        fastCoeff = std::exp (-1.0 / (0.004 * sr));    // 4 ms fast envelope
        slowCoeff = std::exp (-1.0 / (0.045 * sr));    // 45 ms slow envelope
        refractorySamples = static_cast<int64_t> (0.120 * sr); // 120 ms hold-off
        silenceFloorLin = dbToGain (kSilenceThresholdDb);
        reset();
    }

    void reset() noexcept
    {
        fastEnvSq = 0.0;
        slowEnvSq = 0.0;
        samplesSinceOnset = static_cast<int64_t> (10.0 * sr); // Far in past
        sampleCounter = 0;
        hasSeenSignal = false;
        onsetThisSample = false;
    }

    // Returns true on the exact sample where a new pick attack / onset is detected.
    bool processStereo (double l, double r) noexcept
    {
        const double mono = 0.5 * (std::abs (l) + std::abs (r));
        const double e2 = mono * mono;

        fastEnvSq = fastCoeff * fastEnvSq + (1.0 - fastCoeff) * e2;
        slowEnvSq = slowCoeff * slowEnvSq + (1.0 - slowCoeff) * e2;

        const double fastRms = std::sqrt (std::max (0.0, fastEnvSq));
        const double slowRms = std::sqrt (std::max (0.0, slowEnvSq));

        if (fastRms > silenceFloorLin)
            hasSeenSignal = true;

        onsetThisSample = false;
        ++samplesSinceOnset;
        ++sampleCounter;

        // Rising edge ratio + minimum signal threshold above noise floor
        const double onsetThreshold = silenceFloorLin * 2.0; // ~ -49 dBFS
        if (samplesSinceOnset > refractorySamples
            && fastRms > onsetThreshold
            && fastRms > slowRms * 2.1 + silenceFloorLin)
        {
            samplesSinceOnset = 0;
            onsetThisSample = true;
        }

        return onsetThisSample;
    }

    bool didTriggerOnset() const noexcept { return onsetThisSample; }
    int64_t getSamplesSinceLastOnset() const noexcept { return samplesSinceOnset; }
    double getFastRms() const noexcept { return std::sqrt (std::max (0.0, fastEnvSq)); }
    double getSilenceThresholdLinear() const noexcept { return silenceFloorLin; }
    bool hasUsableSignal() const noexcept { return hasSeenSignal; }

private:
    double sr = 48000.0;
    double fastCoeff = 0.99;
    double slowCoeff = 0.999;
    double fastEnvSq = 0.0;
    double slowEnvSq = 0.0;
    double silenceFloorLin = 0.00177828;
    int64_t refractorySamples = 5760;
    int64_t samplesSinceOnset = 480000;
    int64_t sampleCounter = 0;
    bool hasSeenSignal = false;
    bool onsetThisSample = false;
};

} // namespace aurora::dsp
