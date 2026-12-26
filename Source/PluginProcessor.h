#pragma once

#include "Parameters.h"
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

#include <juce_audio_processors/juce_audio_processors.h>

class AuroraSustainProcessor final : public juce::AudioProcessor
{
public:
    AuroraSustainProcessor();
    ~AuroraSustainProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;

    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Aurora Sustain"; }

    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // UI-facing thread-safe accessors
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    aurora::control::MidiMapper& getMidiMapper() noexcept { return midiMapper; }
    const aurora::dsp::WaveformSnapshot& getWaveformSnapshot() const noexcept { return waveformSnapshot; }

    aurora::control::SustainState getSustainState() const noexcept { return stateMachine.getPublishedState(); }
    int getActiveLayerCount() const noexcept { return uiActiveLayers.load (std::memory_order_relaxed); }
    float getInputMeterLevel() const noexcept { return uiInputPeak.load (std::memory_order_relaxed); }
    float getOutputMeterLevel() const noexcept { return uiOutputPeak.load (std::memory_order_relaxed); }
    float getPadMeterLevel() const noexcept { return uiPadPeak.load (std::memory_order_relaxed); }
    bool consumeNoSignalFlash() noexcept { return noSignalFlash.exchange (false, std::memory_order_acq_rel); }
    bool consumeSampleRateNotice() noexcept { return srChangedNotice.exchange (false, std::memory_order_acq_rel); }
    double getCurrentSampleRate() const noexcept { return currentSampleRate; }
    void refreshWaveformSnapshot() noexcept;

    // Thread-safe UI button triggers (lock-free atomic flags consumed on audio thread)
    void triggerCaptureFromUI (bool pressed) noexcept;
    void triggerReleaseFromUI() noexcept;
    void triggerPanicFromUI() noexcept;
    void triggerUndoFromUI() noexcept;
    void triggerTapTempoFromUI() noexcept;

    // Optional offline helper
    void waitForWorkers (int timeoutMs = 2000);
    void flushPendingHostParamUpdates() noexcept;

private:
    template <typename SampleType>
    void processBlockImpl (juce::AudioBuffer<SampleType>& buffer, juce::MidiBuffer& midiMessages);

    template <typename SampleType>
    void processBypassedImpl (juce::AudioBuffer<SampleType>& buffer);

    void handleMidiEvent (const juce::MidiMessage& msg, int64_t absSamplePos) noexcept;
    void executeCapturePress (int64_t pressSamplePos) noexcept;
    void executeCaptureRelease() noexcept;
    void executeRelease() noexcept;
    void executePanic() noexcept;
    void executeUndoLayer() noexcept;
    void executeTapTempo (int64_t absSamplePos) noexcept;
    void finalizePendingCapture() noexcept;
    void cacheParameterPointers() noexcept;
    void syncDspParameters (int numSamples) noexcept;
    void renderSubBlock (int startSample, int numSamples,
                         const double* inL, const double* inR,
                         double* outMainL, double* outMainR,
                         double* outPadL, double* outPadR,
                         bool hasPadBus) noexcept;

    juce::AudioProcessorValueTreeState apvts;
    aurora::control::MidiMapper midiMapper;
    aurora::control::StateMachine stateMachine;
    aurora::control::FootswitchGestures gestures;

    // Cached raw parameter pointers for allocation-free audio thread reads
    std::atomic<float>* pInputTrim = nullptr;
    std::atomic<float>* pCompAmount = nullptr;
    std::atomic<float>* pBoostAmount = nullptr;
    std::atomic<float>* pEngine = nullptr;
    std::atomic<float>* pHoldBehavior = nullptr;
    std::atomic<float>* pLayerOn = nullptr;
    std::atomic<float>* pCaptureLength = nullptr;
    std::atomic<float>* pAttackSkip = nullptr;
    std::atomic<float>* pLoopXfade = nullptr;
    std::atomic<float>* pSwellIn = nullptr;
    std::atomic<float>* pChangeTime = nullptr;
    std::atomic<float>* pReleaseTime = nullptr;
    std::atomic<float>* pHoldDecay = nullptr;
    std::atomic<float>* pMovement = nullptr;
    std::atomic<float>* pSosTime = nullptr;
    std::atomic<float>* pSosDecay = nullptr;
    std::atomic<float>* pSosSend = nullptr;
    std::atomic<float>* pSmear = nullptr;
    std::atomic<float>* pEchoOn = nullptr;
    std::atomic<float>* pEchoTime = nullptr;
    std::atomic<float>* pEchoFeedback = nullptr;
    std::atomic<float>* pEchoLevel = nullptr;
    std::atomic<float>* pEchoTone = nullptr;
    std::atomic<float>* pEchoOnPad = nullptr;
    std::atomic<float>* pEchoTempoSync = nullptr;
    std::atomic<float>* pPadTone = nullptr;
    std::atomic<float>* pPadHpf = nullptr;
    std::atomic<float>* pPadLpf = nullptr;
    std::atomic<float>* pPadWidth = nullptr;
    std::atomic<float>* pLiveLevel = nullptr;
    std::atomic<float>* pPadLevel = nullptr;
    std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pOutputGain = nullptr;
    std::atomic<float>* pOneSwitchMode = nullptr;
    std::atomic<float>* pTrigCapture = nullptr;
    std::atomic<float>* pTrigRelease = nullptr;
    std::atomic<float>* pTrigPanic = nullptr;
    std::atomic<float>* pTrigUndo = nullptr;

    // DSP graph
    aurora::dsp::DCBlocker dcBlocker;
    aurora::dsp::SoftCompressor compressor;
    aurora::dsp::WarmBoost warmBoost;
    aurora::dsp::CaptureRingBuffer ringBuffer;
    aurora::dsp::OnsetDetector onsetDetector;
    aurora::dsp::LoopEngine loopEngine;
    aurora::dsp::SpectralHold spectralHold;
    aurora::dsp::SosDelay sosDelay;
    aurora::dsp::LiveEcho liveEcho;
    aurora::dsp::PadBusProcessor padBus;
    aurora::dsp::SafetyLimiter limiter;

    // Smoothed gains (all >= 10 ms)
    aurora::dsp::SmoothedParam inputGainSmooth;
    aurora::dsp::SmoothedParam liveLevelSmooth;
    aurora::dsp::SmoothedParam padLevelSmooth;
    aurora::dsp::SmoothedParam mixSmooth;
    aurora::dsp::SmoothedParam outputGainSmooth;
    aurora::dsp::SmoothedParam panicGainSmooth;

    // Scratch buffers preallocated in prepareToPlay
    juce::AudioBuffer<double> scratchIn;
    juce::AudioBuffer<double> scratchMain;
    juce::AudioBuffer<double> scratchPad;

    // Audio-thread state
    double currentSampleRate = 48000.0;
    double lastPreparedRate = 0.0;
    int64_t totalSamplesProcessed = 0;
    int currentEngine = aurora::params::kEngineClassicSos;
    int lastEngineMode = aurora::params::kEngineHoldLoop;
    bool echoOnPadFlag = false;
    bool oneSwitchFlag = false;
    bool layerModeFlag = false;
    bool momentaryFlag = false;

    // Expression pedal overrides (higher wins for SOS send)
    std::atomic<float> midiSosSend { 0.0f };
    std::atomic<float> midiPadLevelMod { -1.0f }; // -1 = unused

    // Pending capture recording state (when onset is too recent for full captureLength)
    bool capturePending = false;
    int64_t pendingStartSample = 0;
    int64_t pendingTargetEndSample = 0;
    int pendingMinSamples = 0;
    int pendingMaxSamples = 0;

    // Panic fade state
    bool panicActive = false;

    // Automation edge detection
    bool prevTrigCapture = false;
    bool prevTrigRelease = false;
    bool prevTrigPanic = false;
    bool prevTrigUndo = false;

    // UI lock-free trigger flags
    std::atomic<bool> uiCapturePressed { false };
    std::atomic<bool> uiCaptureReleased { false };
    std::atomic<bool> uiReleasePressed { false };
    std::atomic<bool> uiPanicPressed { false };
    std::atomic<bool> uiUndoPressed { false };
    std::atomic<bool> uiTapPressed { false };

    // UI telemetry & waveform
    aurora::dsp::WaveformSnapshot waveformSnapshot;
    std::atomic<int> uiActiveLayers { 0 };
    std::atomic<float> uiInputPeak { 0.0f };
    std::atomic<float> uiOutputPeak { 0.0f };
    std::atomic<float> uiPadPeak { 0.0f };
    std::atomic<bool> noSignalFlash { false };
    std::atomic<bool> srChangedNotice { false };
    int currentPresetIndex = 0;
    int snapshotThrottleCounter = 0;

    // Host tempo sync cache
    double hostBpm = 120.0;
    bool hostBpmValid = false;

    // Optional tap-tempo calculated time override (written on audio thread, synced cleanly)
    std::atomic<float> pendingTapEchoMs { -1.0f };
    // Lock-free pending parameter toggle flags flushed by UI timer (no host locks on audio thread)
    std::atomic<int> pendingLayerToggle { 0 };
    std::atomic<int> pendingEngineCycle { 0 };
    std::atomic<int> pendingEchoToggle { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AuroraSustainProcessor)
};
