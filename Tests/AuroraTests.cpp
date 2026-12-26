#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "control/FootswitchGestures.h"
#include "control/MidiMapper.h"
#include "control/StateMachine.h"
#include "dsp/Boost.h"
#include "dsp/Compressor.h"
#include "dsp/DspCommon.h"
#include "dsp/Echo.h"
#include "dsp/Filters.h"
#include "dsp/Limiter.h"
#include "dsp/LoopEngine.h"
#include "dsp/OnsetDetector.h"
#include "dsp/RingBuffer.h"
#include "dsp/SosDelay.h"
#include "dsp/SpectralHold.h"

#include <cmath>
#include <random>

using namespace aurora::dsp;
using namespace aurora::control;

TEST_CASE ("Mix law matches Section 3 specification", "[dsp][mix]")
{
    double dry = 0.0, wet = 0.0;

    computeMixLaw (0.0, dry, wet);
    REQUIRE_THAT (dry, Catch::Matchers::WithinAbs (1.0, 1.0e-9));
    REQUIRE_THAT (wet, Catch::Matchers::WithinAbs (0.0, 1.0e-9));

    computeMixLaw (0.5, dry, wet);
    REQUIRE_THAT (dry, Catch::Matchers::WithinAbs (1.0, 1.0e-9));
    REQUIRE_THAT (wet, Catch::Matchers::WithinAbs (1.0, 1.0e-9));

    computeMixLaw (1.0, dry, wet);
    REQUIRE_THAT (dry, Catch::Matchers::WithinAbs (0.0, 1.0e-9));
    REQUIRE_THAT (wet, Catch::Matchers::WithinAbs (1.0, 1.0e-9));

    computeMixLaw (0.25, dry, wet);
    REQUIRE_THAT (dry, Catch::Matchers::WithinAbs (1.0, 1.0e-9));
    REQUIRE_THAT (wet, Catch::Matchers::WithinAbs (0.5, 1.0e-9));
}

TEST_CASE ("Correlation-compensated crossfade endpoints", "[dsp][loop]")
{
    // r = 1 -> equal-gain: (1-t) + t = 1
    REQUIRE_THAT (correlationCrossfade (1.0, 1.0, 0.5, 1.0), Catch::Matchers::WithinAbs (1.0, 1.0e-9));
    // r = 0 -> equal-power: (0.5 + 0.5) / sqrt(0.5) = sqrt(2)
    REQUIRE_THAT (correlationCrossfade (1.0, 1.0, 0.5, 0.0), Catch::Matchers::WithinAbs (std::sqrt (2.0), 1.0e-9));
    // Endpoints are exact
    REQUIRE_THAT (correlationCrossfade (0.7, -0.3, 0.0, 0.4), Catch::Matchers::WithinAbs (0.7, 1.0e-9));
    REQUIRE_THAT (correlationCrossfade (0.7, -0.3, 1.0, 0.4), Catch::Matchers::WithinAbs (-0.3, 1.0e-9));
}

TEST_CASE ("Classic SOS feedback gain & T60 accuracy", "[dsp][sos]")
{
    constexpr double sr = 48000.0;
    const double g = SosDelay::computeFeedbackGain (1.5, 20.0);
    // Spec comment: delay 1.5 s, T60 20 s -> g ≈ 0.60
    REQUIRE_THAT (g, Catch::Matchers::WithinAbs (0.59566, 0.01));

    // Measure actual decay of an impulse over 10 s at T60 = 10 s (should drop ~60 dB +/- 5%)
    SosDelay sos;
    sos.prepare (sr);
    sos.updateParameters (1000.0, 10.0, false, 1.0, 0.0, 50.0, 500.0);
    sos.snapSmoothingToTargets();

    double outL = 0.0, outR = 0.0;
    sos.processStereo (0.5, 0.5, outL, outR); // Single impulse into delay

    // Turn send to 0 after impulse so only recirculating tail plays
    sos.updateParameters (1000.0, 10.0, false, 0.0, 0.0, 50.0, 500.0);
    sos.snapSmoothingToTargets();

    double firstRepeatPeak = 0.0;
    double tenthRepeatPeak = 0.0;
    const int totalSamples = static_cast<int> (sr * 10.5);
    for (int i = 1; i < totalSamples; ++i)
    {
        sos.processStereo (0.0, 0.0, outL, outR);
        const double mag = std::abs (outL);
        if (i >= 47500 && i <= 48500)
            firstRepeatPeak = std::max (firstRepeatPeak, mag);
        if (i >= 479500 && i <= 480500)
            tenthRepeatPeak = std::max (tenthRepeatPeak, mag);
    }

    REQUIRE (firstRepeatPeak > 0.05);
    REQUIRE (tenthRepeatPeak > 0.0);
    const double dropDb = gainToDb (firstRepeatPeak) - gainToDb (tenthRepeatPeak);
    // 9 passes of 1.0 s at T60 = 10 s -> 54 dB drop expected (within 5% tolerance)
    REQUIRE_THAT (dropDb, Catch::Matchers::WithinAbs (54.0, 2.7));
}

TEST_CASE ("Live Echo timing accuracy within 1 ms", "[dsp][echo]")
{
    for (double sr : { 44100.0, 48000.0 })
    {
        LiveEcho echo;
        echo.prepare (sr);
        echo.updateParameters (true, 370.0, 0.0, 100.0, 12000.0);

        double outL = 0.0, outR = 0.0;
        echo.processStereo (1.0, 1.0, outL, outR);

        int peakIdx = -1;
        double peakVal = 0.0;
        const int runSamples = static_cast<int> (0.450 * sr);
        for (int i = 1; i < runSamples; ++i)
        {
            echo.processStereo (0.0, 0.0, outL, outR);
            if (std::abs (outL) > peakVal)
            {
                peakVal = std::abs (outL);
                peakIdx = i;
            }
        }

        const double measuredMs = (static_cast<double> (peakIdx) / sr) * 1000.0;
        REQUIRE_THAT (measuredMs, Catch::Matchers::WithinAbs (370.0, 1.0));
    }
}

TEST_CASE ("Warm Boost is fully bypassed at 0%", "[dsp][boost]")
{
    WarmBoost boost;
    boost.prepare (48000.0, 256);
    boost.setAmount (0.0);

    std::vector<double> l (256), r (256), refL (256), refR (256);
    for (int i = 0; i < 256; ++i)
    {
        l[static_cast<size_t> (i)] = std::sin (kTwoPi * 440.0 * i / 48000.0) * 0.4;
        r[static_cast<size_t> (i)] = std::cos (kTwoPi * 330.0 * i / 48000.0) * 0.4;
        refL[static_cast<size_t> (i)] = l[static_cast<size_t> (i)];
        refR[static_cast<size_t> (i)] = r[static_cast<size_t> (i)];
    }

    boost.processBlock (l.data(), r.data(), 256);
    for (int i = 0; i < 256; ++i)
    {
        REQUIRE (l[static_cast<size_t> (i)] == refL[static_cast<size_t> (i)]);
        REQUIRE (r[static_cast<size_t> (i)] == refR[static_cast<size_t> (i)]);
    }
}

TEST_CASE ("Safety limiter enforces -0.3 dBFS ceiling and catches NaN/Inf", "[dsp][limiter]")
{
    SafetyLimiter lim;
    lim.prepare (48000.0);
    const double ceiling = lim.getCeiling();

    double l = 10.0, r = -25.0;
    REQUIRE_FALSE (lim.processStereo (l, r));
    REQUIRE (std::abs (l) <= ceiling + 1.0e-9);
    REQUIRE (std::abs (r) <= ceiling + 1.0e-9);

    l = std::numeric_limits<double>::quiet_NaN();
    r = std::numeric_limits<double>::infinity();
    REQUIRE (lim.processStereo (l, r));
    REQUIRE (std::isfinite (l));
    REQUIRE (std::isfinite (r));
}

TEST_CASE ("Hold Loop captures cleanly with no excessive clicks and zero infinite drift", "[dsp][loop]")
{
    constexpr double sr = 48000.0;
    CaptureRingBuffer ring;
    ring.prepare (sr);

    // Feed 2 seconds of a clean chord-like steady signal (A minor triad)
    const int feedLen = static_cast<int> (2.0 * sr);
    for (int i = 0; i < feedLen; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double s = 0.25 * std::sin (kTwoPi * 220.0 * t)
                       + 0.20 * std::sin (kTwoPi * 261.63 * t)
                       + 0.20 * std::sin (kTwoPi * 329.63 * t);
        ring.pushStereo (s, s);
    }

    LoopEngine loop;
    loop.prepare (sr);
    loop.setParameters (200.0, 100.0, 200.0, 300.0, 20.0, true); // Infinite hold

    REQUIRE (loop.startCaptureFromRing (ring, 0, static_cast<int> (1.0 * sr), false, false));
    loop.waitForWorker (2000);

    double prevL = 0.0;
    double maxDelta = 0.0;
    double earlyRmsSq = 0.0;
    double lateRmsSq = 0.0;
    int earlyCount = 0;
    int lateCount = 0;

    const int renderLen = static_cast<int> (4.0 * sr);
    for (int i = 0; i < renderLen; ++i)
    {
        double l = 0.0, r = 0.0;
        loop.processStereo (l, r);
        REQUIRE (std::isfinite (l));
        REQUIRE (std::isfinite (r));
        if (i > 0)
            maxDelta = std::max (maxDelta, std::abs (l - prevL));
        prevL = l;

        if (i >= static_cast<int> (0.5 * sr) && i < static_cast<int> (1.5 * sr))
        {
            earlyRmsSq += l * l;
            ++earlyCount;
        }
        if (i >= static_cast<int> (2.5 * sr) && i < static_cast<int> (3.5 * sr))
        {
            lateRmsSq += l * l;
            ++lateCount;
        }
    }

    // No giant discontinuity click
    REQUIRE (maxDelta < 0.25);

    // Infinite hold stays steady within 0.5 dB
    const double earlyDb = gainToDb (std::sqrt (earlyRmsSq / std::max (1, earlyCount)));
    const double lateDb = gainToDb (std::sqrt (lateRmsSq / std::max (1, lateCount)));
    REQUIRE_THAT (lateDb, Catch::Matchers::WithinAbs (earlyDb, 0.5));
}

TEST_CASE ("SpectralHold uses 8192 at 48 kHz and 16384 at 96 kHz and stays finite", "[dsp][spectral]")
{
    SpectralHold sh;
    sh.prepare (48000.0);
    REQUIRE (sh.getFftSize() == 8192);

    CaptureRingBuffer ring;
    ring.prepare (48000.0);
    for (int i = 0; i < 48000; ++i)
    {
        const double s = 0.3 * std::sin (kTwoPi * 440.0 * i / 48000.0);
        ring.pushStereo (s, s);
    }

    sh.setParameters (25.0, 100.0, 200.0, 500.0, 20.0, true);
    REQUIRE (sh.startCaptureFromRing (ring, 0, 24000, false));
    sh.waitForWorker (3000);

    double energy = 0.0;
    for (int i = 0; i < 24000; ++i)
    {
        double l = 0.0, r = 0.0;
        sh.processStereo (l, r);
        REQUIRE (std::isfinite (l));
        REQUIRE (std::isfinite (r));
        energy += l * l;
    }
    REQUIRE (energy > 1.0);

    sh.prepare (96000.0);
    REQUIRE (sh.getFftSize() == 16384);
}

TEST_CASE ("State machine handles edge cases cleanly", "[control][sm]")
{
    StateMachine sm;
    REQUIRE (sm.getState() == SustainState::Idle);

    sm.handleEvent (StateMachine::Event::CapturePress, false, false);
    REQUIRE (sm.getState() == SustainState::Capturing);

    sm.handleEvent (StateMachine::Event::CaptureCompleted, false, false);
    REQUIRE (sm.getState() == SustainState::Holding);

    // Replace while holding
    sm.handleEvent (StateMachine::Event::CapturePress, false, false);
    REQUIRE (sm.getState() == SustainState::Replacing);
    sm.handleEvent (StateMachine::Event::CaptureCompleted, false, false);
    REQUIRE (sm.getState() == SustainState::Holding);

    // Layer while holding
    sm.handleEvent (StateMachine::Event::CapturePress, true, false);
    REQUIRE (sm.getState() == SustainState::Layering);
    sm.handleEvent (StateMachine::Event::CaptureCompleted, true, false);
    REQUIRE (sm.getState() == SustainState::Holding);

    // Capture during Releasing starts a fresh capture
    sm.handleEvent (StateMachine::Event::ReleasePress, false, false);
    REQUIRE (sm.getState() == SustainState::Releasing);
    sm.handleEvent (StateMachine::Event::CapturePress, false, false);
    REQUIRE (sm.getState() == SustainState::Capturing);

    // Momentary release
    sm.handleEvent (StateMachine::Event::CaptureCompleted, false, true);
    sm.handleEvent (StateMachine::Event::CaptureRelease, false, true);
    REQUIRE (sm.getState() == SustainState::Releasing);
}

TEST_CASE ("Footswitch gestures: debounce, one-switch tap/hold, 2s panic", "[control][gestures]")
{
    FootswitchGestures g;
    g.prepare (48000.0);

    // Debounce rejects repeat within 30 ms
    REQUIRE (g.passDebounce (0, 0));
    REQUIRE_FALSE (g.passDebounce (0, 500));
    REQUIRE (g.passDebounce (0, 2000));

    // One-switch short tap fires Capture with original press timestamp
    int64_t ts = -1;
    REQUIRE (g.onOneSwitchCapture (true, 10000, ts) == FootswitchGestures::Gesture::None);
    REQUIRE (g.tick (15000, true) == FootswitchGestures::Gesture::None);
    REQUIRE (g.onOneSwitchCapture (false, 20000, ts) == FootswitchGestures::Gesture::CaptureAtTimestamp);
    REQUIRE (ts == 10000);

    // One-switch >= 800 ms hold fires Release
    REQUIRE (g.onOneSwitchCapture (true, 30000, ts) == FootswitchGestures::Gesture::None);
    REQUIRE (g.tick (30000 + 38400, true) == FootswitchGestures::Gesture::Release);
    REQUIRE (g.onOneSwitchCapture (false, 70000, ts) == FootswitchGestures::Gesture::None);

    // Release hold >= 2 s fires Panic
    g.onReleaseSwitch (true, 100000);
    REQUIRE (g.tick (100000 + 96000, false) == FootswitchGestures::Gesture::Panic);

    // Tap tempo accuracy (500 ms interval)
    REQUIRE (g.registerTap (0) < 0.0);
    REQUIRE_THAT (g.registerTap (24000), Catch::Matchers::WithinAbs (500.0, 0.5));
}

TEST_CASE ("MIDI mapper defaults and XML serialization", "[control][midi]")
{
    MidiMapper mapper;
    REQUIRE (mapper.getBinding (MidiFunction::Capture).number == 80);
    REQUIRE (mapper.getBinding (MidiFunction::Release).number == 81);
    REQUIRE (mapper.getBinding (MidiFunction::SosSend).number == 11);
    REQUIRE_FALSE (mapper.getBinding (MidiFunction::PadLevel).isAssigned());

    mapper.setBinding (MidiFunction::Capture, { BindingKind::Note, 36, 2, PedalType::Momentary });
    auto xml = mapper.toXml();
    REQUIRE (xml != nullptr);

    MidiMapper restored;
    restored.fromXml (*xml);
    const auto b = restored.getBinding (MidiFunction::Capture);
    REQUIRE (b.kind == BindingKind::Note);
    REQUIRE (b.number == 36);
    REQUIRE (b.channel == 2);
}

TEST_CASE ("Fuzz test across multiple sample rates keeps output finite and bounded", "[dsp][fuzz]")
{
    std::mt19937 rng (42u);
    std::uniform_real_distribution<double> dist (-1.5, 1.5);

    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        DCBlocker dc;
        SoftCompressor comp;
        SosDelay sos;
        LiveEcho echo;
        PadBusProcessor pad;
        SafetyLimiter lim;

        dc.prepare (sr);
        comp.prepare (sr);
        sos.prepare (sr);
        echo.prepare (sr);
        pad.prepare (sr);
        lim.prepare (sr);

        comp.setAmount (0.8);
        sos.updateParameters (500.0, 15.0, false, 0.9, 0.6, 50.0, 500.0);
        echo.updateParameters (true, 250.0, 85.0, 90.0, 4500.0);
        pad.updateParameters (90.0, 8000.0, 40.0, 150.0);

        for (int i = 0; i < 4096; ++i)
        {
            double l = dc.processSample (0, dist (rng));
            double r = dc.processSample (1, dist (rng));
            comp.processStereo (l, r);
            double sL = 0.0, sR = 0.0, eL = 0.0, eR = 0.0;
            sos.processStereo (l, r, sL, sR);
            pad.processStereo (sL, sR);
            echo.processStereo (l, r, eL, eR);
            double outL = l + sL + eL;
            double outR = r + sR + eR;
            lim.processStereo (outL, outR);
            REQUIRE (std::isfinite (outL));
            REQUIRE (std::isfinite (outR));
            REQUIRE (std::abs (outL) <= lim.getCeiling() + 1.0e-6);
            REQUIRE (std::abs (outR) <= lim.getCeiling() + 1.0e-6);
        }
    }
}
