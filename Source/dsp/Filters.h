#pragma once

#include "DspCommon.h"

namespace aurora::dsp
{

// 1-pole DC blocker (~10 Hz) keeping recursive state in double precision
class DCBlocker
{
public:
    void prepare (double sampleRate, double cutoffHz = 10.0) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        r = std::exp (-kTwoPi * std::clamp (cutoffHz, 2.0, 40.0) / sr);
        reset();
    }

    void reset() noexcept
    {
        x1[0] = x1[1] = 0.0;
        y1[0] = y1[1] = 0.0;
    }

    double processSample (int ch, double x) noexcept
    {
        const double y = x - x1[ch] + r * y1[ch];
        if (! std::isfinite (y))
        {
            reset();
            return 0.0;
        }
        x1[ch] = x;
        y1[ch] = y;
        return y;
    }

private:
    double sr = 48000.0;
    double r = 0.9987;
    double x1[2] { 0.0, 0.0 };
    double y1[2] { 0.0, 0.0 };
};

// Direct Form II Transposed biquad in double precision
class Biquad
{
public:
    void reset() noexcept
    {
        z1 = 0.0;
        z2 = 0.0;
    }

    void setLowPass (double sr, double freqHz, double q = 0.70710678) noexcept
    {
        const double f = std::clamp (freqHz, 15.0, 0.45 * sr);
        const double w0 = kTwoPi * f / sr;
        const double cosW = std::cos (w0);
        const double sinW = std::sin (w0);
        const double alpha = sinW / (2.0 * std::max (0.1, q));
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 - cosW) * 0.5) / a0;
        b1 = (1.0 - cosW) / a0;
        b2 = b0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void setHighPass (double sr, double freqHz, double q = 0.70710678) noexcept
    {
        const double f = std::clamp (freqHz, 10.0, 0.45 * sr);
        const double w0 = kTwoPi * f / sr;
        const double cosW = std::cos (w0);
        const double sinW = std::sin (w0);
        const double alpha = sinW / (2.0 * std::max (0.1, q));
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 + cosW) * 0.5) / a0;
        b1 = -(1.0 + cosW) / a0;
        b2 = b0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void setLowShelf (double sr, double freqHz, double gainDb, double slope = 0.70710678) noexcept
    {
        const double f = std::clamp (freqHz, 20.0, 0.45 * sr);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = kTwoPi * f / sr;
        const double cosW = std::cos (w0);
        const double sinW = std::sin (w0);
        const double alpha = sinW / (2.0 * std::max (0.1, slope));
        const double sq = 2.0 * std::sqrt (A) * alpha;
        const double a0 = (A + 1.0) + (A - 1.0) * cosW + sq;
        b0 = (A * ((A + 1.0) - (A - 1.0) * cosW + sq)) / a0;
        b1 = (2.0 * A * ((A - 1.0) - (A + 1.0) * cosW)) / a0;
        b2 = (A * ((A + 1.0) - (A - 1.0) * cosW - sq)) / a0;
        a1 = (-2.0 * ((A - 1.0) + (A + 1.0) * cosW)) / a0;
        a2 = ((A + 1.0) + (A - 1.0) * cosW - sq) / a0;
    }

    void setHighShelf (double sr, double freqHz, double gainDb, double slope = 0.70710678) noexcept
    {
        const double f = std::clamp (freqHz, 20.0, 0.45 * sr);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = kTwoPi * f / sr;
        const double cosW = std::cos (w0);
        const double sinW = std::sin (w0);
        const double alpha = sinW / (2.0 * std::max (0.1, slope));
        const double sq = 2.0 * std::sqrt (A) * alpha;
        const double a0 = (A + 1.0) - (A - 1.0) * cosW + sq;
        b0 = (A * ((A + 1.0) + (A - 1.0) * cosW + sq)) / a0;
        b1 = (-2.0 * A * ((A - 1.0) + (A + 1.0) * cosW)) / a0;
        b2 = (A * ((A + 1.0) + (A - 1.0) * cosW - sq)) / a0;
        a1 = (2.0 * ((A - 1.0) - (A + 1.0) * cosW)) / a0;
        a2 = ((A + 1.0) - (A - 1.0) * cosW - sq) / a0;
    }

    double processSample (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (! std::isfinite (y) || ! std::isfinite (z1) || ! std::isfinite (z2))
        {
            reset();
            return 0.0;
        }
        return y;
    }

private:
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;
};

// Pad bus conditioning: HPF (20..1000 Hz), LPF (1..20 kHz), Tilt EQ (-100..+100), Stereo Width (0..200%)
class PadBusProcessor
{
public:
    void prepare (double sampleRate) noexcept
    {
        sr = std::max (1000.0, sampleRate);
        lastHpf = -1.0;
        lastLpf = -1.0;
        lastTilt = 1000.0;
        widthSmooth.prepare (sr, 20.0, 1.0);
        reset();
        updateFilters (90.0, 8000.0, 0.0);
    }

    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            hpf[c].reset();
            lpf[c].reset();
            lowShelf[c].reset();
            highShelf[c].reset();
        }
    }

    void updateParameters (double hpfHz, double lpfHz, double tiltPct, double widthPct) noexcept
    {
        if (std::abs (hpfHz - lastHpf) > 0.25 || std::abs (lpfHz - lastLpf) > 1.0 || std::abs (tiltPct - lastTilt) > 0.25)
            updateFilters (hpfHz, lpfHz, tiltPct);

        widthSmooth.setTarget (std::clamp (widthPct * 0.01, 0.0, 2.0));
    }

    void processStereo (double& l, double& r) noexcept
    {
        l = hpf[0].processSample (l);
        r = hpf[1].processSample (r);

        l = lpf[0].processSample (l);
        r = lpf[1].processSample (r);

        if (tiltActive)
        {
            l = highShelf[0].processSample (lowShelf[0].processSample (l));
            r = highShelf[1].processSample (lowShelf[1].processSample (r));
        }

        const double w = widthSmooth.next();
        const double mid = 0.5 * (l + r);
        const double side = 0.5 * (l - r) * w;
        l = mid + side;
        r = mid - side;
    }

private:
    void updateFilters (double hpfHz, double lpfHz, double tiltPct) noexcept
    {
        lastHpf = hpfHz;
        lastLpf = lpfHz;
        lastTilt = tiltPct;

        const double gainDb = std::clamp (tiltPct * 0.09, -9.0, 9.0);
        tiltActive = std::abs (gainDb) > 0.05;

        for (int c = 0; c < 2; ++c)
        {
            hpf[c].setHighPass (sr, hpfHz, 0.7071);
            lpf[c].setLowPass (sr, lpfHz, 0.7071);
            lowShelf[c].setLowShelf (sr, 650.0, -gainDb, 0.65);
            highShelf[c].setHighShelf (sr, 650.0, gainDb, 0.65);
        }
    }

    double sr = 48000.0;
    double lastHpf = -1.0;
    double lastLpf = -1.0;
    double lastTilt = 1000.0;
    bool tiltActive = false;

    Biquad hpf[2];
    Biquad lpf[2];
    Biquad lowShelf[2];
    Biquad highShelf[2];
    SmoothedParam widthSmooth;
};

} // namespace aurora::dsp
