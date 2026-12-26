#pragma once

#include "PluginProcessor.h"
#include "ui/CaptureButton.h"
#include "ui/Knob.h"
#include "ui/LookAndFeel.h"
#include "ui/MidiLearnOverlay.h"
#include "ui/WaveformView.h"

#include <array>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

class AuroraSustainEditor final : public juce::AudioProcessorEditor,
                                  private juce::Timer
{
public:
    explicit AuroraSustainEditor (AuroraSustainProcessor&);
    ~AuroraSustainEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;

private:
    static constexpr int kBaseW = 1040;
    static constexpr int kBaseH = 640;

    void timerCallback() override;
    void startMidiLearn (aurora::control::MidiFunction fn);
    void cancelMidiLearn();
    void updateEngineButtons();
    void updateMidiTableLabels();
    void updateContextualKnobs();
    void layoutContent();

    struct AdvancedDrawer final : public juce::Component
    {
        AuroraSustainEditor* owner = nullptr;
        std::array<juce::Label, aurora::control::MidiMapper::kNumFunctions> fnLabels;
        std::array<juce::Label, aurora::control::MidiMapper::kNumFunctions> bindLabels;
        std::array<juce::TextButton, aurora::control::MidiMapper::kNumFunctions> learnButtons;

        juce::Label chLabel;
        juce::ComboBox chBox;
        juce::Label behLabel;
        juce::ComboBox behBox;
        juce::ToggleButton oneSwitchToggle { "One-Switch Mode (Tap=Cap, 800ms=Rel)" };
        juce::ToggleButton echoOnPadToggle { "Echo on Pad" };
        juce::ToggleButton tempoSyncToggle { "Host Tempo Sync (Dotted 8th)" };
        juce::TextButton resetMidiBtn { "Reset MIDI Defaults" };
        juce::TextButton saveGlobalBtn { "Save Global Default" };
        juce::TextButton closeBtn { "Close" };

        std::unique_ptr<aurora::ui::AuroraKnob> attackSkipKnob;
        std::unique_ptr<aurora::ui::AuroraKnob> sosSendKnob;
        std::unique_ptr<aurora::ui::AuroraKnob> movementKnob;

        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> behAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> oneSwitchAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> echoOnPadAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> tempoSyncAttach;

        void paint (juce::Graphics& g) override;
        void resized() override;
    };

    AuroraSustainProcessor& processor;
    aurora::ui::AuroraLookAndFeel laf;
    juce::Component content;

    // Header
    juce::ComboBox presetBox;
    juce::TextButton prevPresetBtn { "<" };
    juce::TextButton nextPresetBtn { ">" };
    juce::TextButton engineSosBtn { "CLASSIC SOS" };
    juce::TextButton engineLoopBtn { "HOLD LOOP" };
    juce::TextButton engineSmoothBtn { "HOLD SMOOTH" };
    juce::TextButton advBtn { "ADV" };
    juce::TextButton panicBtn { "PANIC" };
    juce::Label midiStatusLabel;

    // Live Signal knobs & controls
    std::unique_ptr<aurora::ui::AuroraKnob> inputTrimKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> compKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> boostKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> liveLevelKnob;

    juce::TextButton echoToggleBtn { "ECHO ON" };
    juce::TextButton tapBtn { "TAP" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> echoToggleAttach;
    std::unique_ptr<aurora::ui::AuroraKnob> echoTimeKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> echoFeedbackKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> echoLevelKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> echoToneKnob;

    // Sustained Signal controls
    aurora::ui::WaveformView waveformView;
    aurora::ui::CaptureButton captureBtn;
    juce::TextButton releaseBtn { "RELEASE" };
    juce::TextButton layerBtn { "LAYER" };
    juce::TextButton undoBtn { "UNDO" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> layerAttach;

    // Engine parameter knobs
    std::unique_ptr<aurora::ui::AuroraKnob> capLenKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> swellInKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> changeTimeKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> releaseTimeKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> holdDecayKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> loopXfadeKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> movementMainKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> sosTimeKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> sosDecayKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> sosSendMainKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> smearKnob;

    // Pad conditioning & Mixer row
    std::unique_ptr<aurora::ui::AuroraKnob> padHpfKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> padLpfKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> padToneKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> padWidthKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> padLevelKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> mixKnob;
    std::unique_ptr<aurora::ui::AuroraKnob> outputKnob;

    // Overlays
    AdvancedDrawer advDrawer;
    aurora::ui::MidiLearnOverlay learnOverlay;

    // Visual state
    float animPhase = 0.0f;
    float midiLedAlpha = 0.0f;
    float noSignalAlpha = 0.0f;
    float srNoticeAlpha = 0.0f;
    uint32_t lastMidiCounter = 0;
    int lastDisplayedEngine = -1;
    bool advVisible = false;
    juce::String lastMidiText { "MIDI IDLE" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AuroraSustainEditor)
};
