#include "Parameters.h"

namespace aurora::params
{

static void setParamRaw (juce::AudioProcessorValueTreeState& apvts, const char* id, float plainValue)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto dbRange = [] (float lo, float hi, float step = 0.1f)
    {
        return juce::NormalisableRange<float> (lo, hi, step);
    };

    auto skewRange = [] (float lo, float hi, float skew, float step = 0.1f)
    {
        juce::NormalisableRange<float> r (lo, hi, step);
        r.setSkewForCentre (skew);
        return r;
    };

    auto formatDecay = [] (float v, int) -> juce::String
    {
        if (v >= 120.5f)
            return "Infinite";
        return juce::String (v, v < 10.0f ? 1 : 0) + " s";
    };

    auto formatLevelDb = [] (float v, int) -> juce::String
    {
        if (v <= -59.5f)
            return "-inf dB";
        return juce::String (v, 1) + " dB";
    };

    auto formatMsOrSec = [] (float ms, int) -> juce::String
    {
        if (ms >= 1000.0f)
            return juce::String (ms * 0.001f, 2) + " s";
        return juce::String (ms, 0) + " ms";
    };

    auto formatHz = [] (float hz, int) -> juce::String
    {
        if (hz >= 1000.0f)
            return juce::String (hz * 0.001f, 2) + " kHz";
        return juce::String (hz, 0) + " Hz";
    };

    auto formatPct = [] (float v, int) -> juce::String
    {
        return juce::String (v, 0) + " %";
    };

    // Input conditioning
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kInputTrim, 1 }, "Input Trim", dbRange (-24.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return juce::String (v, 1) + " dB"; })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kCompAmount, 1 }, "Compressor", dbRange (0.0f, 100.0f, 0.5f), 30.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kBoostAmount, 1 }, "Warm Boost", dbRange (0.0f, 100.0f, 0.5f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    // Engine & Hold behavior
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { kEngine, 1 }, "Engine",
        juce::StringArray { "Classic SOS", "Hold Loop", "Hold Smooth" }, kEngineHoldLoop));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { kHoldBehavior, 1 }, "Hold Behavior",
        juce::StringArray { "Latch", "Momentary" }, kBehaviorLatch));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kLayerOn, 1 }, "Layer", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kCaptureLength, 1 }, "Capture Length",
        skewRange (250.0f, 8000.0f, 2000.0f, 1.0f), 2000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kAttackSkip, 1 }, "Attack Skip",
        dbRange (0.0f, 500.0f, 1.0f), 150.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kLoopXfade, 1 }, "Loop Crossfade",
        skewRange (10.0f, 1000.0f, 200.0f, 1.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kSwellIn, 1 }, "Swell In",
        skewRange (10.0f, 5000.0f, 600.0f, 1.0f), 600.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kChangeTime, 1 }, "Chord Change",
        skewRange (20.0f, 5000.0f, 500.0f, 1.0f), 500.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kReleaseTime, 1 }, "Release Time",
        skewRange (20.0f, 15000.0f, 2500.0f, 1.0f), 3000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kHoldDecay, 1 }, "Sustain",
        skewRange (2.0f, kInfiniteDecayValue, 30.0f, 0.5f), kInfiniteDecayValue,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatDecay)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kMovement, 1 }, "Movement",
        dbRange (0.0f, 100.0f, 0.5f), 25.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    // Classic SOS
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kSosTime, 1 }, "SOS Delay Time",
        skewRange (500.0f, 4000.0f, 1500.0f, 1.0f), 1500.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kSosDecay, 1 }, "SOS Decay",
        skewRange (2.0f, kInfiniteDecayValue, 20.0f, 0.5f), 20.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatDecay)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kSosSend, 1 }, "SOS Send",
        dbRange (0.0f, 100.0f, 0.5f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kSmear, 1 }, "Smear",
        dbRange (0.0f, 100.0f, 0.5f), 20.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    // Live Echo
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kEchoOn, 1 }, "Echo", true));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kEchoTime, 1 }, "Echo Time",
        skewRange (50.0f, 2000.0f, 370.0f, 1.0f), 370.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMsOrSec)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kEchoFeedback, 1 }, "Echo Feedback",
        dbRange (0.0f, 90.0f, 0.5f), 35.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kEchoLevel, 1 }, "Echo Level",
        dbRange (0.0f, 100.0f, 0.5f), 25.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kEchoTone, 1 }, "Echo Tone",
        skewRange (1000.0f, 12000.0f, 4500.0f, 1.0f), 4500.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatHz)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kEchoOnPad, 1 }, "Echo on Pad", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kEchoTempoSync, 1 }, "Echo Host Sync", false));

    // Pad bus tone & stereo
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kPadTone, 1 }, "Pad Tone",
        dbRange (-100.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return (v > 0.0f ? "+" : "") + juce::String (v, 0); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kPadHpf, 1 }, "Pad High-Pass",
        skewRange (20.0f, 1000.0f, 150.0f, 1.0f), 90.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatHz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kPadLpf, 1 }, "Pad Low-Pass",
        skewRange (1000.0f, 20000.0f, 6000.0f, 1.0f), 8000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatHz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kPadWidth, 1 }, "Stereo Width",
        dbRange (0.0f, 200.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    // Mixer & Output
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kLiveLevel, 1 }, "Live Level",
        skewRange (kMinusInfDbValue, 6.0f, -6.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatLevelDb)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kPadLevel, 1 }, "Sustained Level",
        skewRange (kMinusInfDbValue, 6.0f, -6.0f, 0.1f), -6.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatLevelDb)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kMix, 1 }, "Dry/Wet",
        dbRange (0.0f, 100.0f, 0.5f), 50.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatPct)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { kOutputGain, 1 }, "Output",
        dbRange (-24.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float v, int) { return juce::String (v, 1) + " dB"; })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kOneSwitchMode, 1 }, "One-Switch Mode", false));

    // Automatable edge-triggered actions
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kTrigCapture, 1 }, "Trigger Capture", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kTrigRelease, 1 }, "Trigger Release", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kTrigPanic, 1 }, "Trigger Panic", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { kTrigUndo, 1 }, "Trigger Undo Layer", false));

    return layout;
}

static void applyDefaults (juce::AudioProcessorValueTreeState& apvts)
{
    setParamRaw (apvts, kInputTrim, 0.0f);
    setParamRaw (apvts, kCompAmount, 30.0f);
    setParamRaw (apvts, kBoostAmount, 0.0f);
    setParamRaw (apvts, kHoldBehavior, static_cast<float> (kBehaviorLatch));
    setParamRaw (apvts, kLayerOn, 0.0f);
    setParamRaw (apvts, kCaptureLength, 2000.0f);
    setParamRaw (apvts, kAttackSkip, 150.0f);
    setParamRaw (apvts, kLoopXfade, 250.0f);
    setParamRaw (apvts, kSwellIn, 600.0f);
    setParamRaw (apvts, kChangeTime, 500.0f);
    setParamRaw (apvts, kReleaseTime, 3000.0f);
    setParamRaw (apvts, kHoldDecay, kInfiniteDecayValue);
    setParamRaw (apvts, kMovement, 25.0f);
    setParamRaw (apvts, kSosTime, 1500.0f);
    setParamRaw (apvts, kSosDecay, 20.0f);
    setParamRaw (apvts, kSosSend, 0.0f);
    setParamRaw (apvts, kSmear, 20.0f);
    setParamRaw (apvts, kEchoOn, 1.0f);
    setParamRaw (apvts, kEchoTime, 370.0f);
    setParamRaw (apvts, kEchoFeedback, 35.0f);
    setParamRaw (apvts, kEchoLevel, 25.0f);
    setParamRaw (apvts, kEchoTone, 4500.0f);
    setParamRaw (apvts, kEchoOnPad, 0.0f);
    setParamRaw (apvts, kEchoTempoSync, 0.0f);
    setParamRaw (apvts, kPadTone, 0.0f);
    setParamRaw (apvts, kPadHpf, 90.0f);
    setParamRaw (apvts, kPadLpf, 8000.0f);
    setParamRaw (apvts, kPadWidth, 100.0f);
    setParamRaw (apvts, kLiveLevel, 0.0f);
    setParamRaw (apvts, kPadLevel, -6.0f);
    setParamRaw (apvts, kMix, 50.0f);
    setParamRaw (apvts, kOutputGain, 0.0f);
}

const std::vector<FactoryPreset>& getFactoryPresets()
{
    static const std::vector<FactoryPreset> presets =
    {
        { "Classic SOS 1500", [] (auto& a)
          {
              applyDefaults (a);
              setParamRaw (a, kEngine, static_cast<float> (kEngineClassicSos));
              setParamRaw (a, kSosTime, 1500.0f);
              setParamRaw (a, kSosDecay, 20.0f);
              setParamRaw (a, kSmear, 22.0f);
              setParamRaw (a, kSwellIn, 750.0f);
              setParamRaw (a, kEchoTime, 370.0f);
              setParamRaw (a, kEchoFeedback, 35.0f);
              setParamRaw (a, kEchoLevel, 26.0f);
              setParamRaw (a, kPadLevel, -5.0f);
              setParamRaw (a, kPadLpf, 7200.0f);
          } },
        { "Warm Infinite Hold", [] (auto& a)
          {
              applyDefaults (a);
              setParamRaw (a, kEngine, static_cast<float> (kEngineHoldLoop));
              setParamRaw (a, kHoldDecay, kInfiniteDecayValue);
              setParamRaw (a, kCaptureLength, 2200.0f);
              setParamRaw (a, kLoopXfade, 300.0f);
              setParamRaw (a, kSwellIn, 600.0f);
              setParamRaw (a, kChangeTime, 550.0f);
              setParamRaw (a, kPadTone, -18.0f);
              setParamRaw (a, kPadLpf, 6200.0f);
              setParamRaw (a, kPadWidth, 125.0f);
              setParamRaw (a, kPadLevel, -5.5f);
          } },
        { "Smooth Pad", [] (auto& a)
          {
              applyDefaults (a);
              setParamRaw (a, kEngine, static_cast<float> (kEngineHoldSmooth));
              setParamRaw (a, kMovement, 42.0f);
              setParamRaw (a, kCaptureLength, 2000.0f);
              setParamRaw (a, kSwellIn, 900.0f);
              setParamRaw (a, kChangeTime, 900.0f);
              setParamRaw (a, kReleaseTime, 4500.0f);
              setParamRaw (a, kPadHpf, 110.0f);
              setParamRaw (a, kPadLpf, 6800.0f);
              setParamRaw (a, kPadWidth, 145.0f);
              setParamRaw (a, kPadLevel, -5.0f);
              setParamRaw (a, kEchoLevel, 28.0f);
          } },
        { "Momentary Swell", [] (auto& a)
          {
              applyDefaults (a);
              setParamRaw (a, kEngine, static_cast<float> (kEngineHoldLoop));
              setParamRaw (a, kHoldBehavior, static_cast<float> (kBehaviorMomentary));
              setParamRaw (a, kSwellIn, 220.0f);
              setParamRaw (a, kReleaseTime, 1800.0f);
              setParamRaw (a, kLoopXfade, 180.0f);
              setParamRaw (a, kPadLevel, -4.5f);
          } },
        { "Echo Lead 370", [] (auto& a)
          {
              applyDefaults (a);
              setParamRaw (a, kEngine, static_cast<float> (kEngineClassicSos));
              setParamRaw (a, kCompAmount, 45.0f);
              setParamRaw (a, kBoostAmount, 28.0f);
              setParamRaw (a, kEchoOn, 1.0f);
              setParamRaw (a, kEchoTime, 370.0f);
              setParamRaw (a, kEchoFeedback, 38.0f);
              setParamRaw (a, kEchoLevel, 32.0f);
              setParamRaw (a, kEchoTone, 4200.0f);
              setParamRaw (a, kPadLevel, -8.0f);
              setParamRaw (a, kMix, 50.0f);
          } }
    };
    return presets;
}

void applyPreset (juce::AudioProcessorValueTreeState& apvts, int presetIndex)
{
    const auto& presets = getFactoryPresets();
    if (presetIndex >= 0 && presetIndex < static_cast<int> (presets.size()))
        presets[static_cast<size_t> (presetIndex)].apply (apvts);
}

} // namespace aurora::params
