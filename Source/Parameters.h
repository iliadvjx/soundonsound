#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <vector>

namespace aurora::params
{

// Stable versioned parameter IDs (v1)
inline constexpr const char* kInputTrim     = "input_trim";
inline constexpr const char* kCompAmount    = "comp_amount";
inline constexpr const char* kBoostAmount   = "boost_amount";
inline constexpr const char* kEngine        = "engine";
inline constexpr const char* kHoldBehavior  = "hold_behavior";
inline constexpr const char* kLayerOn       = "layer_on";
inline constexpr const char* kCaptureLength = "capture_length";
inline constexpr const char* kAttackSkip    = "attack_skip";
inline constexpr const char* kLoopXfade     = "loop_xfade";
inline constexpr const char* kSwellIn       = "swell_in";
inline constexpr const char* kChangeTime    = "change_time";
inline constexpr const char* kReleaseTime   = "release_time";
inline constexpr const char* kHoldDecay     = "hold_decay";
inline constexpr const char* kMovement      = "movement";
inline constexpr const char* kSosTime       = "sos_time";
inline constexpr const char* kSosDecay      = "sos_decay";
inline constexpr const char* kSosSend       = "sos_send";
inline constexpr const char* kSmear         = "smear";
inline constexpr const char* kEchoOn        = "echo_on";
inline constexpr const char* kEchoTime      = "echo_time";
inline constexpr const char* kEchoFeedback  = "echo_feedback";
inline constexpr const char* kEchoLevel     = "echo_level";
inline constexpr const char* kEchoTone      = "echo_tone";
inline constexpr const char* kEchoOnPad     = "echo_on_pad";
inline constexpr const char* kEchoTempoSync = "echo_tempo_sync";
inline constexpr const char* kPadTone       = "pad_tone";
inline constexpr const char* kPadHpf        = "pad_hpf";
inline constexpr const char* kPadLpf        = "pad_lpf";
inline constexpr const char* kPadWidth      = "pad_width";
inline constexpr const char* kLiveLevel     = "live_level";
inline constexpr const char* kPadLevel      = "pad_level";
inline constexpr const char* kMix           = "mix";
inline constexpr const char* kOutputGain    = "output_gain";
inline constexpr const char* kOneSwitchMode = "one_switch_mode";

// Automatable edge-triggered action parameters
inline constexpr const char* kTrigCapture   = "trig_capture";
inline constexpr const char* kTrigRelease   = "trig_release";
inline constexpr const char* kTrigPanic     = "trig_panic";
inline constexpr const char* kTrigUndo      = "trig_undo";

inline constexpr int kEngineClassicSos = 0;
inline constexpr int kEngineHoldLoop   = 1;
inline constexpr int kEngineHoldSmooth = 2;

inline constexpr int kBehaviorLatch     = 0;
inline constexpr int kBehaviorMomentary = 1;

inline constexpr float kInfiniteDecayValue = 121.0f;
inline constexpr float kMinusInfDbValue    = -60.0f;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

struct FactoryPreset
{
    const char* name;
    void (*apply) (juce::AudioProcessorValueTreeState& apvts);
};

const std::vector<FactoryPreset>& getFactoryPresets();
void applyPreset (juce::AudioProcessorValueTreeState& apvts, int presetIndex);

} // namespace aurora::params
