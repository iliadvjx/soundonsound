#include "PluginProcessor.h"
#include "PluginEditor.h"

AuroraSustainProcessor::AuroraSustainProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",   juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Pad Bus", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "AuroraParameters", aurora::params::createParameterLayout())
{
    cacheParameterPointers();
    midiMapper.loadGlobalDefault();
}

AuroraSustainProcessor::~AuroraSustainProcessor() = default;

void AuroraSustainProcessor::cacheParameterPointers() noexcept
{
    pInputTrim     = apvts.getRawParameterValue (aurora::params::kInputTrim);
    pCompAmount    = apvts.getRawParameterValue (aurora::params::kCompAmount);
    pBoostAmount   = apvts.getRawParameterValue (aurora::params::kBoostAmount);
    pEngine        = apvts.getRawParameterValue (aurora::params::kEngine);
    pHoldBehavior  = apvts.getRawParameterValue (aurora::params::kHoldBehavior);
    pLayerOn       = apvts.getRawParameterValue (aurora::params::kLayerOn);
    pCaptureLength = apvts.getRawParameterValue (aurora::params::kCaptureLength);
    pAttackSkip    = apvts.getRawParameterValue (aurora::params::kAttackSkip);
    pLoopXfade     = apvts.getRawParameterValue (aurora::params::kLoopXfade);
    pSwellIn       = apvts.getRawParameterValue (aurora::params::kSwellIn);
    pChangeTime    = apvts.getRawParameterValue (aurora::params::kChangeTime);
    pReleaseTime   = apvts.getRawParameterValue (aurora::params::kReleaseTime);
    pHoldDecay     = apvts.getRawParameterValue (aurora::params::kHoldDecay);
    pMovement      = apvts.getRawParameterValue (aurora::params::kMovement);
    pSosTime       = apvts.getRawParameterValue (aurora::params::kSosTime);
    pSosDecay      = apvts.getRawParameterValue (aurora::params::kSosDecay);
    pSosSend       = apvts.getRawParameterValue (aurora::params::kSosSend);
    pSmear         = apvts.getRawParameterValue (aurora::params::kSmear);
    pEchoOn        = apvts.getRawParameterValue (aurora::params::kEchoOn);
    pEchoTime      = apvts.getRawParameterValue (aurora::params::kEchoTime);
    pEchoFeedback  = apvts.getRawParameterValue (aurora::params::kEchoFeedback);
    pEchoLevel     = apvts.getRawParameterValue (aurora::params::kEchoLevel);
    pEchoTone      = apvts.getRawParameterValue (aurora::params::kEchoTone);
    pEchoOnPad     = apvts.getRawParameterValue (aurora::params::kEchoOnPad);
    pEchoTempoSync = apvts.getRawParameterValue (aurora::params::kEchoTempoSync);
    pPadTone       = apvts.getRawParameterValue (aurora::params::kPadTone);
    pPadHpf        = apvts.getRawParameterValue (aurora::params::kPadHpf);
    pPadLpf        = apvts.getRawParameterValue (aurora::params::kPadLpf);
    pPadWidth      = apvts.getRawParameterValue (aurora::params::kPadWidth);
    pLiveLevel     = apvts.getRawParameterValue (aurora::params::kLiveLevel);
    pPadLevel      = apvts.getRawParameterValue (aurora::params::kPadLevel);
    pMix           = apvts.getRawParameterValue (aurora::params::kMix);
    pOutputGain    = apvts.getRawParameterValue (aurora::params::kOutputGain);
    pOneSwitchMode = apvts.getRawParameterValue (aurora::params::kOneSwitchMode);
    pTrigCapture   = apvts.getRawParameterValue (aurora::params::kTrigCapture);
    pTrigRelease   = apvts.getRawParameterValue (aurora::params::kTrigRelease);
    pTrigPanic     = apvts.getRawParameterValue (aurora::params::kTrigPanic);
    pTrigUndo      = apvts.getRawParameterValue (aurora::params::kTrigUndo);
}

void AuroraSustainProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const double safeRate = std::max (8000.0, sampleRate);
    const int safeBlock = std::clamp (samplesPerBlock, 64, aurora::dsp::kMaxScratchBlock);

    if (lastPreparedRate > 0.0 && std::abs (lastPreparedRate - safeRate) > 1.0)
        srChangedNotice.store (true, std::memory_order_release);

    currentSampleRate = safeRate;
    lastPreparedRate = safeRate;

    dcBlocker.prepare (safeRate, 10.0);
    compressor.prepare (safeRate);
    warmBoost.prepare (safeRate, safeBlock);
    ringBuffer.prepare (safeRate);
    onsetDetector.prepare (safeRate);
    loopEngine.prepare (safeRate);
    spectralHold.prepare (safeRate);
    sosDelay.prepare (safeRate);
    liveEcho.prepare (safeRate);
    padBus.prepare (safeRate);
    limiter.prepare (safeRate);
    gestures.prepare (safeRate);
    stateMachine.reset();

    inputGainSmooth.prepare (safeRate, 15.0, 1.0);
    liveLevelSmooth.prepare (safeRate, 15.0, 1.0);
    padLevelSmooth.prepare (safeRate, 15.0, aurora::dsp::dbToGain (-6.0));
    mixSmooth.prepare (safeRate, 15.0, 0.5);
    outputGainSmooth.prepare (safeRate, 15.0, 1.0);
    panicGainSmooth.prepare (safeRate, 50.0, 1.0);

    scratchIn.setSize (2, safeBlock, false, true, false);
    scratchMain.setSize (2, safeBlock, false, true, false);
    scratchPad.setSize (2, safeBlock, false, true, false);

    totalSamplesProcessed = 0;
    capturePending = false;
    panicActive = false;
    prevTrigCapture = false;
    prevTrigRelease = false;
    prevTrigPanic = false;
    prevTrigUndo = false;
    snapshotThrottleCounter = 0;

    setLatencySamples (0); // Strictly zero latency on the live signal path
}

void AuroraSustainProcessor::releaseResources()
{
}

bool AuroraSustainProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();

    const bool validIn = (mainIn == juce::AudioChannelSet::mono() || mainIn == juce::AudioChannelSet::stereo());
    const bool validMainOut = (mainOut == juce::AudioChannelSet::mono() || mainOut == juce::AudioChannelSet::stereo());

    if (! validIn || ! validMainOut)
        return false;

    // Disallow stereo -> mono mismatch only if needed, or accept cleanly
    if (mainIn == juce::AudioChannelSet::stereo() && mainOut == juce::AudioChannelSet::mono())
        return false;

    // Optional second output bus (Pad Bus): disabled or stereo
    if (layouts.outputBuses.size() > 1)
    {
        const auto padOut = layouts.outputBuses[1];
        if (! padOut.isDisabled() && padOut != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void AuroraSustainProcessor::triggerCaptureFromUI (bool pressed) noexcept
{
    if (pressed)
        uiCapturePressed.store (true, std::memory_order_release);
    else
        uiCaptureReleased.store (true, std::memory_order_release);
}

void AuroraSustainProcessor::triggerReleaseFromUI() noexcept
{
    uiReleasePressed.store (true, std::memory_order_release);
}

void AuroraSustainProcessor::triggerPanicFromUI() noexcept
{
    uiPanicPressed.store (true, std::memory_order_release);
}

void AuroraSustainProcessor::triggerUndoFromUI() noexcept
{
    uiUndoPressed.store (true, std::memory_order_release);
}

void AuroraSustainProcessor::triggerTapTempoFromUI() noexcept
{
    uiTapPressed.store (true, std::memory_order_release);
}

void AuroraSustainProcessor::executeCapturePress (int64_t pressSamplePos) noexcept
{
    const int engine = currentEngine;

    if (engine == aurora::params::kEngineClassicSos)
    {
        sosDelay.triggerAutoSwell();
        stateMachine.handleEvent (aurora::control::StateMachine::Event::CapturePress, layerModeFlag, momentaryFlag);
        stateMachine.handleEvent (aurora::control::StateMachine::Event::CaptureCompleted, layerModeFlag, momentaryFlag);
        return;
    }

    // Check recent signal energy (-55 dBFS threshold) before replacing any good pad
    const int checkSamples = std::min (ringBuffer.getAvailableSamples(),
                                       static_cast<int> (std::llround (0.450 * currentSampleRate)));
    const double peak = ringBuffer.getRecentPeak (checkSamples);
    if (peak < aurora::dsp::dbToGain (aurora::dsp::OnsetDetector::kSilenceThresholdDb))
    {
        noSignalFlash.store (true, std::memory_order_release);
        return; // Never replace a good pad with silence
    }

    const double capLenMs = std::clamp (static_cast<double> (pCaptureLength->load()), 250.0, 8000.0);
    const double attackSkipMs = std::clamp (static_cast<double> (pAttackSkip->load()), 0.0, 500.0);
    const int desiredSamples = static_cast<int> (std::llround (capLenMs * 0.001 * currentSampleRate));
    const int attackSkipSamples = static_cast<int> (std::llround (attackSkipMs * 0.001 * currentSampleRate));
    const int minSamples = static_cast<int> (std::llround (0.250 * currentSampleRate));

    // How many samples ago did the press occur (useful for one-switch mode release firing)
    const int64_t pressAgo = std::max<int64_t> (0, totalSamplesProcessed - pressSamplePos);
    const int64_t sinceOnset = onsetDetector.getSamplesSinceLastOnset();
    const int64_t availableAfterAttack = std::max<int64_t> (0, sinceOnset - attackSkipSamples);

    stateMachine.handleEvent (aurora::control::StateMachine::Event::CapturePress, layerModeFlag, momentaryFlag);

    if (availableAfterAttack >= minSamples && sinceOnset <= static_cast<int64_t> (ringBuffer.getAvailableSamples()))
    {
        // Window is already available in the recent past!
        const int useLen = static_cast<int> (std::min<int64_t> (desiredSamples, availableAfterAttack));
        const int endAgo = static_cast<int> (std::min<int64_t> (ringBuffer.getAvailableSamples() - useLen, pressAgo));
        const int safeEndAgo = std::max (0, endAgo);

        if (availableAfterAttack >= desiredSamples)
        {
            if (engine == aurora::params::kEngineHoldLoop)
                loopEngine.startCaptureFromRing (ringBuffer, safeEndAgo, desiredSamples, layerModeFlag, momentaryFlag);
            else
                spectralHold.startCaptureFromRing (ringBuffer, safeEndAgo, desiredSamples, layerModeFlag);

            capturePending = false;
            stateMachine.handleEvent (aurora::control::StateMachine::Event::CaptureCompleted, layerModeFlag, momentaryFlag);
            return;
        }
        else
        {
            // Keep recording until desiredSamples reached or a new onset arrives (min 250 ms)
            capturePending = true;
            pendingStartSample = totalSamplesProcessed - availableAfterAttack;
            pendingTargetEndSample = pendingStartSample + desiredSamples;
            pendingMinSamples = minSamples;
            pendingMaxSamples = desiredSamples;
            return;
        }
    }

    // Fallback when onset was very recent or chord has rung long past the detector:
    // if enough steady sustain already exists in recent past, grab it immediately; otherwise wait for window.
    if (sinceOnset > static_cast<int64_t> (0.350 * currentSampleRate) && ringBuffer.getAvailableSamples() >= desiredSamples)
    {
        const int safeEndAgo = static_cast<int> (std::min<int64_t> (pressAgo, ringBuffer.getAvailableSamples() - desiredSamples));
        if (engine == aurora::params::kEngineHoldLoop)
            loopEngine.startCaptureFromRing (ringBuffer, std::max (0, safeEndAgo), desiredSamples, layerModeFlag, momentaryFlag);
        else
            spectralHold.startCaptureFromRing (ringBuffer, std::max (0, safeEndAgo), desiredSamples, layerModeFlag);

        capturePending = false;
        stateMachine.handleEvent (aurora::control::StateMachine::Event::CaptureCompleted, layerModeFlag, momentaryFlag);
    }
    else
    {
        // Wait for attack skip + capture length (or next onset after 250 ms)
        capturePending = true;
        pendingStartSample = totalSamplesProcessed + std::max<int64_t> (0, attackSkipSamples - sinceOnset);
        pendingTargetEndSample = pendingStartSample + desiredSamples;
        pendingMinSamples = minSamples;
        pendingMaxSamples = desiredSamples;
    }
}

void AuroraSustainProcessor::finalizePendingCapture() noexcept
{
    if (! capturePending)
        return;

    const int64_t captured = totalSamplesProcessed - pendingStartSample;
    const int useLen = std::clamp (static_cast<int> (captured), pendingMinSamples, pendingMaxSamples);
    const int avail = ringBuffer.getAvailableSamples();
    if (avail < std::min (pendingMinSamples, useLen))
    {
        capturePending = false;
        return;
    }

    const int safeLen = std::min (useLen, avail);
    if (currentEngine == aurora::params::kEngineHoldLoop)
        loopEngine.startCaptureFromRing (ringBuffer, 0, safeLen, layerModeFlag, momentaryFlag);
    else if (currentEngine == aurora::params::kEngineHoldSmooth)
        spectralHold.startCaptureFromRing (ringBuffer, 0, safeLen, layerModeFlag);

    capturePending = false;
    stateMachine.handleEvent (aurora::control::StateMachine::Event::CaptureCompleted, layerModeFlag, momentaryFlag);
}

void AuroraSustainProcessor::executeCaptureRelease() noexcept
{
    if (momentaryFlag && currentEngine != aurora::params::kEngineClassicSos)
    {
        if (capturePending)
            finalizePendingCapture();
        stateMachine.handleEvent (aurora::control::StateMachine::Event::CaptureRelease, layerModeFlag, true);
        loopEngine.triggerRelease();
        spectralHold.triggerRelease();
    }
}

void AuroraSustainProcessor::executeRelease() noexcept
{
    capturePending = false;
    stateMachine.handleEvent (aurora::control::StateMachine::Event::ReleasePress, layerModeFlag, momentaryFlag);
    loopEngine.triggerRelease();
    spectralHold.triggerRelease();
    sosDelay.triggerRelease();
}

void AuroraSustainProcessor::executePanic() noexcept
{
    capturePending = false;
    panicActive = true;
    panicGainSmooth.setTarget (0.0, 50.0);
    loopEngine.triggerPanic (50.0);
    spectralHold.triggerPanic (50.0);
    sosDelay.triggerFastClear (50.0);
    stateMachine.handleEvent (aurora::control::StateMachine::Event::Panic, layerModeFlag, momentaryFlag);
}

void AuroraSustainProcessor::executeUndoLayer() noexcept
{
    if (currentEngine == aurora::params::kEngineHoldLoop)
        loopEngine.undoLastLayer();
    else if (currentEngine == aurora::params::kEngineHoldSmooth)
        spectralHold.undoLastLayer();
}

void AuroraSustainProcessor::executeTapTempo (int64_t absSamplePos) noexcept
{
    const double ms = gestures.registerTap (absSamplePos);
    if (ms > 0.0)
        pendingTapEchoMs.store (static_cast<float> (ms), std::memory_order_release);
}

void AuroraSustainProcessor::handleMidiEvent (const juce::MidiMessage& msg, int64_t absSamplePos) noexcept
{
    if (! msg.isController() && ! msg.isNoteOn() && ! msg.isNoteOff())
        return;

    midiMapper.recordActivity (msg);

    const int64_t nowMs = static_cast<int64_t> (std::llround (static_cast<double> (absSamplePos) * 1000.0 / currentSampleRate));
    if (midiMapper.processLearnIfActive (msg, nowMs))
        return;

    const int gCh = midiMapper.getGlobalChannel();
    auto isSwitchDown = [&] (const juce::MidiMessage& m, const aurora::control::MidiBinding& b) noexcept -> std::pair<bool, bool>
    {
        if (b.kind == aurora::control::BindingKind::CC && m.isController())
            return { true, m.getControllerValue() >= 64 };
        if (b.kind == aurora::control::BindingKind::Note)
        {
            if (m.isNoteOn())
                return { true, m.getVelocity() > 0 };
            if (m.isNoteOff())
                return { true, false };
        }
        return { false, false };
    };

    // Continuous expression pedals first
    {
        const auto bSos = midiMapper.getBinding (aurora::control::MidiFunction::SosSend);
        if (bSos.matches (msg, gCh) && msg.isController())
            midiSosSend.store (bSos.mapContinuous (msg.getControllerValue()), std::memory_order_relaxed);

        const auto bPad = midiMapper.getBinding (aurora::control::MidiFunction::PadLevel);
        if (bPad.matches (msg, gCh) && msg.isController())
            midiPadLevelMod.store (bPad.mapContinuous (msg.getControllerValue()), std::memory_order_relaxed);
    }

    // Capture / Replace
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::Capture);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && gestures.passDebounce (isDown ? 0 : 1, absSamplePos))
            {
                if (oneSwitchFlag && b.pedalType == aurora::control::PedalType::Momentary)
                {
                    int64_t pressTs = absSamplePos;
                    const auto g = gestures.onOneSwitchCapture (isDown, absSamplePos, pressTs);
                    if (g == aurora::control::FootswitchGestures::Gesture::CaptureAtTimestamp)
                        executeCapturePress (pressTs);
                }
                else
                {
                    if (b.pedalType == aurora::control::PedalType::Latching)
                    {
                        executeCapturePress (absSamplePos);
                    }
                    else
                    {
                        if (isDown)
                            executeCapturePress (absSamplePos);
                        else
                            executeCaptureRelease();
                    }
                }
            }
        }
    }

    // Release (hold 2s = Panic)
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::Release);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && gestures.passDebounce (isDown ? 2 : 3, absSamplePos))
            {
                gestures.onReleaseSwitch (isDown && b.pedalType == aurora::control::PedalType::Momentary, absSamplePos);
                if (isDown || b.pedalType == aurora::control::PedalType::Latching)
                    executeRelease();
            }
        }
    }

    // Layer toggle (lock-free; host notified on message thread)
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::LayerToggle);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && (isDown || b.pedalType == aurora::control::PedalType::Latching) && gestures.passDebounce (4, absSamplePos))
                pendingLayerToggle.fetch_add (1, std::memory_order_release);
        }
    }

    // Engine cycle (lock-free; host notified on message thread)
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::EngineCycle);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && (isDown || b.pedalType == aurora::control::PedalType::Latching) && gestures.passDebounce (5, absSamplePos))
                pendingEngineCycle.fetch_add (1, std::memory_order_release);
        }
    }

    // Echo toggle (lock-free; host notified on message thread)
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::EchoToggle);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && (isDown || b.pedalType == aurora::control::PedalType::Latching) && gestures.passDebounce (6, absSamplePos))
                pendingEchoToggle.fetch_add (1, std::memory_order_release);
        }
    }

    // Tap tempo
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::TapTempo);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && (isDown || b.pedalType == aurora::control::PedalType::Latching) && gestures.passDebounce (7, absSamplePos))
                executeTapTempo (absSamplePos);
        }
    }

    // Undo last layer
    {
        const auto b = midiMapper.getBinding (aurora::control::MidiFunction::UndoLayer);
        if (b.matches (msg, gCh))
        {
            const auto [valid, isDown] = isSwitchDown (msg, b);
            if (valid && (isDown || b.pedalType == aurora::control::PedalType::Latching) && gestures.passDebounce (8, absSamplePos))
                executeUndoLayer();
        }
    }
}

void AuroraSustainProcessor::syncDspParameters (int numSamples) noexcept
{
    juce::ignoreUnused (numSamples);

    currentEngine = static_cast<int> (std::llround (pEngine->load()));
    momentaryFlag = (static_cast<int> (std::llround (pHoldBehavior->load())) == aurora::params::kBehaviorMomentary);
    layerModeFlag = (pLayerOn->load() >= 0.5f);
    echoOnPadFlag = (pEchoOnPad->load() >= 0.5f);
    oneSwitchFlag = (pOneSwitchMode->load() >= 0.5f);

    // Handle smooth crossfade transition if user switched engine while holding
    if (currentEngine != lastEngineMode)
    {
        if (lastEngineMode == aurora::params::kEngineHoldLoop)
            loopEngine.triggerRelease();
        else if (lastEngineMode == aurora::params::kEngineHoldSmooth)
            spectralHold.triggerRelease();
        else if (lastEngineMode == aurora::params::kEngineClassicSos)
            sosDelay.triggerFastClear (80.0);
        lastEngineMode = currentEngine;
    }

    // Edge-triggered automatable parameters
    const bool tCap = (pTrigCapture->load() >= 0.5f);
    const bool tRel = (pTrigRelease->load() >= 0.5f);
    const bool tPan = (pTrigPanic->load() >= 0.5f);
    const bool tUndo = (pTrigUndo->load() >= 0.5f);

    if (tCap && ! prevTrigCapture)
        executeCapturePress (totalSamplesProcessed);
    else if (! tCap && prevTrigCapture && momentaryFlag)
        executeCaptureRelease();
    prevTrigCapture = tCap;

    if (tRel && ! prevTrigRelease)
        executeRelease();
    prevTrigRelease = tRel;

    if (tPan && ! prevTrigPanic)
        executePanic();
    prevTrigPanic = tPan;

    if (tUndo && ! prevTrigUndo)
        executeUndoLayer();
    prevTrigUndo = tUndo;

    // UI button flags (lock-free)
    if (uiCapturePressed.exchange (false, std::memory_order_acq_rel))
        executeCapturePress (totalSamplesProcessed);
    if (uiCaptureReleased.exchange (false, std::memory_order_acq_rel))
        executeCaptureRelease();
    if (uiReleasePressed.exchange (false, std::memory_order_acq_rel))
        executeRelease();
    if (uiPanicPressed.exchange (false, std::memory_order_acq_rel))
        executePanic();
    if (uiUndoPressed.exchange (false, std::memory_order_acq_rel))
        executeUndoLayer();
    if (uiTapPressed.exchange (false, std::memory_order_acq_rel))
        executeTapTempo (totalSamplesProcessed);

    // Input conditioning
    inputGainSmooth.setTarget (aurora::dsp::dbToGain (static_cast<double> (pInputTrim->load())));
    compressor.setAmount (static_cast<double> (pCompAmount->load()) * 0.01);
    warmBoost.setAmount (static_cast<double> (pBoostAmount->load()) * 0.01);

    // Hold engines
    const double xfadeMs = static_cast<double> (pLoopXfade->load());
    const double swellMs = static_cast<double> (pSwellIn->load());
    const double changeMs = static_cast<double> (pChangeTime->load());
    const double relMs = static_cast<double> (pReleaseTime->load());
    const double holdDecayRaw = static_cast<double> (pHoldDecay->load());
    const bool holdInf = (holdDecayRaw >= 120.5);
    const double movePct = static_cast<double> (pMovement->load());

    loopEngine.setParameters (xfadeMs, swellMs, changeMs, relMs, holdDecayRaw, holdInf);
    spectralHold.setParameters (movePct, swellMs, changeMs, relMs, holdDecayRaw, holdInf);

    // Classic SOS delay
    const double sosTimeMs = static_cast<double> (pSosTime->load());
    const double sosDecayRaw = static_cast<double> (pSosDecay->load());
    const bool sosInf = (sosDecayRaw >= 120.5);
    const double paramSosSend = static_cast<double> (pSosSend->load()) * 0.01;
    const double exprSosSend = static_cast<double> (midiSosSend.load (std::memory_order_relaxed));
    const double effSosSend = std::max (paramSosSend, exprSosSend);
    const double smear01 = static_cast<double> (pSmear->load()) * 0.01;

    sosDelay.updateParameters (sosTimeMs, sosDecayRaw, sosInf, effSosSend, smear01, swellMs, relMs);

    // Live Echo (optional host tempo sync: dotted 8th at current BPM)
    double echoTimeMs = static_cast<double> (pEchoTime->load());
    if (pEchoTempoSync->load() >= 0.5f && hostBpmValid && hostBpm > 20.0)
        echoTimeMs = std::clamp ((60000.0 / hostBpm) * 0.75, 50.0, 2000.0);

    liveEcho.updateParameters (pEchoOn->load() >= 0.5f,
                               echoTimeMs,
                               static_cast<double> (pEchoFeedback->load()),
                               static_cast<double> (pEchoLevel->load()),
                               static_cast<double> (pEchoTone->load()));

    // Pad bus conditioning
    padBus.updateParameters (static_cast<double> (pPadHpf->load()),
                             static_cast<double> (pPadLpf->load()),
                             static_cast<double> (pPadTone->load()),
                             static_cast<double> (pPadWidth->load()));

    // Mixer & Output gains
    const double liveDb = static_cast<double> (pLiveLevel->load());
    const double padDb = static_cast<double> (pPadLevel->load());
    double padGainLin = (padDb <= -59.5) ? 0.0 : aurora::dsp::dbToGain (padDb);
    const float midiPad = midiPadLevelMod.load (std::memory_order_relaxed);
    if (midiPad >= 0.0f)
        padGainLin *= static_cast<double> (midiPad);

    liveLevelSmooth.setTarget ((liveDb <= -59.5) ? 0.0 : aurora::dsp::dbToGain (liveDb));
    padLevelSmooth.setTarget (padGainLin);
    mixSmooth.setTarget (static_cast<double> (pMix->load()) * 0.01);
    outputGainSmooth.setTarget (aurora::dsp::dbToGain (static_cast<double> (pOutputGain->load())));
}

void AuroraSustainProcessor::renderSubBlock (int startSample, int numSamples,
                                             const double* inL, const double* inR,
                                             double* outMainL, double* outMainR,
                                             double* outPadL, double* outPadR,
                                             bool hasPadBus) noexcept
{
    float blockInPeak = 0.0f;
    float blockOutPeak = 0.0f;
    float blockPadPeak = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const int idx = startSample + i;
        const int64_t absSample = totalSamplesProcessed + i;

        // Long-press gestures check (2s Release = Panic, 800ms One-Switch = Release)
        const auto g = gestures.tick (absSample, oneSwitchFlag);
        if (g == aurora::control::FootswitchGestures::Gesture::Panic)
            executePanic();
        else if (g == aurora::control::FootswitchGestures::Gesture::Release)
            executeRelease();

        double liveL = aurora::dsp::sanitize (inL[idx]);
        double liveR = aurora::dsp::sanitize (inR[idx]);

        blockInPeak = std::max (blockInPeak, static_cast<float> (std::max (std::abs (liveL), std::abs (liveR))));

        // Tap guitar input ONLY (never plugin output) into capture ring buffer & onset detector
        ringBuffer.pushStereo (liveL, liveR);
        const bool isNewOnset = onsetDetector.processStereo (liveL, liveR);

        // Pending capture finalization (when waiting for full Capture Length or next onset after 250 ms)
        if (capturePending)
        {
            const int64_t capturedSoFar = absSample - pendingStartSample;
            if (capturedSoFar >= pendingMaxSamples || (isNewOnset && capturedSoFar >= pendingMinSamples))
                finalizePendingCapture();
        }

        // Render all sustain engines smoothly so switching or releasing never cuts tails
        double loopL = 0.0, loopR = 0.0;
        double specL = 0.0, specR = 0.0;
        double sosL = 0.0, sosR = 0.0;

        if (loopEngine.hasAnySounding())
            loopEngine.processStereo (loopL, loopR);
        if (spectralHold.hasAnySounding())
            spectralHold.processStereo (specL, specR);
        if (currentEngine == aurora::params::kEngineClassicSos || sosDelay.hasSignal())
            sosDelay.processStereo (liveL, liveR, sosL, sosR);

        double padL = loopL + specL + sosL;
        double padR = loopR + specR + sosR;

        // Pad bus tone / HPF / LPF / Stereo Width
        padBus.processStereo (padL, padR);

        // Echo receives live signal (+ optionally pad bus when Echo on Pad is enabled)
        const double echoInL = liveL + (echoOnPadFlag ? padL * 0.65 : 0.0);
        const double echoInR = liveR + (echoOnPadFlag ? padR * 0.65 : 0.0);
        double echoL = 0.0, echoR = 0.0;
        liveEcho.processStereo (echoInL, echoInR, echoL, echoR);

        // Exact Mix Law from Section 3
        double dryGain = 1.0, wetGain = 1.0;
        aurora::dsp::computeMixLaw (mixSmooth.next(), dryGain, wetGain);

        const double liveLvl = liveLevelSmooth.next();
        const double padLvl = padLevelSmooth.next();
        const double outG = outputGainSmooth.next();
        const double panicG = panicGainSmooth.next();

        double mainL = (dryGain * liveLvl * liveL + wetGain * (echoL + padLvl * padL)) * outG * panicG;
        double mainR = (dryGain * liveLvl * liveR + wetGain * (echoR + padLvl * padR)) * outG * panicG;

        // Zero-latency safety limiter (-0.3 dBFS) + NaN/Inf guard
        if (limiter.processStereo (mainL, mainR))
        {
            liveEcho.reset();
            sosDelay.reset();
        }

        outMainL[idx] = mainL;
        outMainR[idx] = mainR;

        if (hasPadBus)
        {
            double busL = padL * padLvl * panicG;
            double busR = padR * padLvl * panicG;
            outPadL[idx] = aurora::dsp::sanitize (busL);
            outPadR[idx] = aurora::dsp::sanitize (busR);
        }

        blockOutPeak = std::max (blockOutPeak, static_cast<float> (std::max (std::abs (mainL), std::abs (mainR))));
        blockPadPeak = std::max (blockPadPeak, static_cast<float> (std::max (std::abs (padL), std::abs (padR))));
    }

    totalSamplesProcessed += numSamples;

    // Complete Panic reset cleanly once fade reaches silence
    if (panicActive && ! panicGainSmooth.isSmoothing() && panicGainSmooth.current <= 1.0e-5)
    {
        loopEngine.reset();
        spectralHold.reset();
        sosDelay.reset();
        liveEcho.reset();
        padBus.reset();
        ringBuffer.reset();
        panicActive = false;
        panicGainSmooth.reset (1.0);
        stateMachine.handleEvent (aurora::control::StateMachine::Event::ReleaseFinished, layerModeFlag, momentaryFlag);
    }

    // Track Release completion for state machine lamp
    if (stateMachine.getState() == aurora::control::SustainState::Releasing)
    {
        if (loopEngine.isIdle() && spectralHold.isIdle() && ! sosDelay.hasSignal())
            stateMachine.handleEvent (aurora::control::StateMachine::Event::ReleaseFinished, layerModeFlag, momentaryFlag);
    }

    const int activeLayers = (currentEngine == aurora::params::kEngineHoldLoop)
                                 ? loopEngine.getActiveLayerCount()
                                 : ((currentEngine == aurora::params::kEngineHoldSmooth)
                                        ? spectralHold.getActiveLayerCount()
                                        : (sosDelay.hasSignal() ? 1 : 0));
    uiActiveLayers.store (activeLayers, std::memory_order_relaxed);

    // Smooth peak meters for UI
    uiInputPeak.store (std::max (blockInPeak, uiInputPeak.load (std::memory_order_relaxed) * 0.85f), std::memory_order_relaxed);
    uiOutputPeak.store (std::max (blockOutPeak, uiOutputPeak.load (std::memory_order_relaxed) * 0.85f), std::memory_order_relaxed);
    uiPadPeak.store (std::max (blockPadPeak, uiPadPeak.load (std::memory_order_relaxed) * 0.85f), std::memory_order_relaxed);
}

template <typename SampleType>
void AuroraSustainProcessor::processBlockImpl (juce::AudioBuffer<SampleType>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // Fetch host BPM if tempo sync is enabled
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
            {
                hostBpm = *bpm;
                hostBpmValid = true;
            }
        }
    }

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    auto mainBusIn = getBusBuffer (buffer, true, 0);
    auto mainBusOut = getBusBuffer (buffer, false, 0);
    const auto* padBusInfo = (getBusCount (false) > 1) ? getBus (false, 1) : nullptr;
    const bool hasPadBus = (padBusInfo != nullptr && padBusInfo->isEnabled());
    auto padBusOut = hasPadBus ? getBusBuffer (buffer, false, 1) : juce::AudioBuffer<SampleType>();

    const int inCh = mainBusIn.getNumChannels();
    const int outCh = mainBusOut.getNumChannels();
    if (inCh <= 0 || outCh <= 0)
        return;

    // Process in chunks <= scratch capacity (zero allocation even if host sends > 4096 samples)
    const int chunkMax = scratchIn.getNumSamples();
    syncDspParameters (numSamples);

    int processed = 0;
    while (processed < numSamples)
    {
        const int chunkLen = std::min (chunkMax, numSamples - processed);
        double* inL = scratchIn.getWritePointer (0);
        double* inR = scratchIn.getWritePointer (1);
        double* outMainL = scratchMain.getWritePointer (0);
        double* outMainR = scratchMain.getWritePointer (1);
        double* outPadL = scratchPad.getWritePointer (0);
        double* outPadR = scratchPad.getWritePointer (1);

        const SampleType* srcL = mainBusIn.getReadPointer (0) + processed;
        const SampleType* srcR = (inCh > 1 ? mainBusIn.getReadPointer (1) : mainBusIn.getReadPointer (0)) + processed;

        for (int i = 0; i < chunkLen; ++i)
        {
            double l = aurora::dsp::sanitize (static_cast<double> (srcL[i]));
            double r = aurora::dsp::sanitize (static_cast<double> (srcR[i]));
            const double inG = inputGainSmooth.next();
            l *= inG;
            r *= inG;
            // Exact Section 3 order: Input Trim -> DC Blocker -> Compressor -> Warm Boost
            l = dcBlocker.processSample (0, l);
            r = dcBlocker.processSample (1, r);
            compressor.processStereo (l, r);
            inL[i] = l;
            inR[i] = r;
        }

        // Apply 2x minimum-phase IIR warm boost on conditioned input buffer (bypassed at 0%)
        warmBoost.processBlock (inL, inR, chunkLen);

        // Sample-accurate MIDI splitting within the chunk
        int cursor = 0;
        for (const auto metadata : midiMessages)
        {
            const int evPos = metadata.samplePosition;
            if (evPos < processed || evPos >= processed + chunkLen)
                continue;

            const int localPos = evPos - processed;
            if (localPos > cursor)
            {
                renderSubBlock (cursor, localPos - cursor, inL, inR, outMainL, outMainR, outPadL, outPadR, hasPadBus);
                cursor = localPos;
            }
            handleMidiEvent (metadata.getMessage(), totalSamplesProcessed);
        }

        if (cursor < chunkLen)
            renderSubBlock (cursor, chunkLen - cursor, inL, inR, outMainL, outMainR, outPadL, outPadR, hasPadBus);

        // Write back to host output buffers (mono or stereo)
        SampleType* dstL = mainBusOut.getWritePointer (0) + processed;
        if (outCh == 1)
        {
            for (int i = 0; i < chunkLen; ++i)
                dstL[i] = static_cast<SampleType> (0.5 * (outMainL[i] + outMainR[i]));
        }
        else
        {
            SampleType* dstR = mainBusOut.getWritePointer (1) + processed;
            for (int i = 0; i < chunkLen; ++i)
            {
                dstL[i] = static_cast<SampleType> (outMainL[i]);
                dstR[i] = static_cast<SampleType> (outMainR[i]);
            }
        }

        if (hasPadBus && padBusOut.getNumChannels() >= 2)
        {
            SampleType* pdL = padBusOut.getWritePointer (0) + processed;
            SampleType* pdR = padBusOut.getWritePointer (1) + processed;
            for (int i = 0; i < chunkLen; ++i)
            {
                pdL[i] = static_cast<SampleType> (outPadL[i]);
                pdR[i] = static_cast<SampleType> (outPadR[i]);
            }
        }

        processed += chunkLen;
    }

    // Refresh waveform display snapshot atomics (lightweight, lock-free)
    snapshotThrottleCounter += numSamples;
    if (snapshotThrottleCounter >= static_cast<int> (currentSampleRate * 0.04)) // ~25 Hz
    {
        snapshotThrottleCounter = 0;
        refreshWaveformSnapshot();
    }
}

void AuroraSustainProcessor::flushPendingHostParamUpdates() noexcept
{
    const float tapMs = pendingTapEchoMs.exchange (-1.0f, std::memory_order_acq_rel);
    if (tapMs > 0.0f)
    {
        if (auto* p = apvts.getParameter (aurora::params::kEchoTime))
            p->setValueNotifyingHost (p->convertTo0to1 (tapMs));
    }

    const int layerToggles = pendingLayerToggle.exchange (0, std::memory_order_acq_rel);
    if ((layerToggles & 1) != 0)
    {
        if (auto* p = apvts.getParameter (aurora::params::kLayerOn))
            p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f);
    }

    const int engineCycles = pendingEngineCycle.exchange (0, std::memory_order_acq_rel);
    if (engineCycles > 0)
    {
        if (auto* p = apvts.getParameter (aurora::params::kEngine))
        {
            const int cur = static_cast<int> (std::llround (pEngine->load()));
            const int next = (cur + engineCycles) % 3;
            p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (next)));
        }
    }

    const int echoToggles = pendingEchoToggle.exchange (0, std::memory_order_acq_rel);
    if ((echoToggles & 1) != 0)
    {
        if (auto* p = apvts.getParameter (aurora::params::kEchoOn))
            p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f);
    }
}

template <typename SampleType>
void AuroraSustainProcessor::processBypassedImpl (juce::AudioBuffer<SampleType>& buffer)
{
    juce::ScopedNoDenormals noDenormals;
    // Soft bypass: keep passing live audio cleanly without clearing tails
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    auto mainBusIn = getBusBuffer (buffer, true, 0);
    auto mainBusOut = getBusBuffer (buffer, false, 0);
    const int outCh = mainBusOut.getNumChannels();
    for (int ch = 0; ch < outCh; ++ch)
    {
        const int srcCh = std::min (ch, mainBusIn.getNumChannels() - 1);
        if (mainBusOut.getWritePointer (ch) != mainBusIn.getReadPointer (srcCh))
            mainBusOut.copyFrom (ch, 0, mainBusIn, srcCh, 0, numSamples);
    }
}

void AuroraSustainProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    processBlockImpl<float> (buffer, midiMessages);
}

void AuroraSustainProcessor::processBlock (juce::AudioBuffer<double>& buffer, juce::MidiBuffer& midiMessages)
{
    processBlockImpl<double> (buffer, midiMessages);
}

void AuroraSustainProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    processBypassedImpl<float> (buffer);
}

void AuroraSustainProcessor::processBlockBypassed (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&)
{
    processBypassedImpl<double> (buffer);
}

void AuroraSustainProcessor::refreshWaveformSnapshot() noexcept
{
    waveformSnapshot.engineMode.store (currentEngine, std::memory_order_relaxed);
    if (currentEngine == aurora::params::kEngineHoldLoop)
    {
        loopEngine.updateWaveformSnapshot (waveformSnapshot);
    }
    else if (currentEngine == aurora::params::kEngineClassicSos)
    {
        waveformSnapshot.hasContent.store (sosDelay.hasSignal(), std::memory_order_relaxed);
        waveformSnapshot.playheadNorm.store (static_cast<float> (sosDelay.getPlayheadNorm()), std::memory_order_relaxed);
        waveformSnapshot.sosDecayNorm.store (static_cast<float> (sosDelay.getEnergyNorm()), std::memory_order_relaxed);
        waveformSnapshot.sosSendNorm.store (static_cast<float> (sosDelay.getCurrentSend()), std::memory_order_relaxed);
        waveformSnapshot.activeLayers.store (sosDelay.hasSignal() ? 1 : 0, std::memory_order_relaxed);
    }
    else
    {
        waveformSnapshot.hasContent.store (spectralHold.hasAnySounding(), std::memory_order_relaxed);
        waveformSnapshot.activeLayers.store (spectralHold.getActiveLayerCount(), std::memory_order_relaxed);
    }
}

void AuroraSustainProcessor::waitForWorkers (int timeoutMs)
{
    loopEngine.waitForWorker (timeoutMs);
    spectralHold.waitForWorker (timeoutMs);
}

juce::AudioProcessorEditor* AuroraSustainProcessor::createEditor()
{
    return new AuroraSustainEditor (*this);
}

int AuroraSustainProcessor::getNumPrograms()
{
    return static_cast<int> (aurora::params::getFactoryPresets().size());
}

int AuroraSustainProcessor::getCurrentProgram()
{
    return currentPresetIndex;
}

void AuroraSustainProcessor::setCurrentProgram (int index)
{
    const auto& presets = aurora::params::getFactoryPresets();
    if (index >= 0 && index < static_cast<int> (presets.size()))
    {
        currentPresetIndex = index;
        aurora::params::applyPreset (apvts, index);
    }
}

const juce::String AuroraSustainProcessor::getProgramName (int index)
{
    const auto& presets = aurora::params::getFactoryPresets();
    if (index >= 0 && index < static_cast<int> (presets.size()))
        return presets[static_cast<size_t> (index)].name;
    return {};
}

void AuroraSustainProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    auto xml = state.createXml();
    if (! xml)
        return;

    xml->setAttribute ("presetIndex", currentPresetIndex);
    if (auto midiXml = midiMapper.toXml())
        xml->addChildElement (midiXml.release());

    copyXmlToBinary (*xml, destData);
}

void AuroraSustainProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (! xml || ! xml->hasTagName (apvts.state.getType()))
        return;

    currentPresetIndex = std::clamp (xml->getIntAttribute ("presetIndex", 0), 0, std::max (0, getNumPrograms() - 1));
    if (auto* midiXml = xml->getChildByName ("AuroraMidiMap"))
        midiMapper.fromXml (*midiXml);

    // Strip nested midiXml before replacing APVTS ValueTree
    xml->deleteAllChildElementsWithTagName ("AuroraMidiMap");
    const auto newTree = juce::ValueTree::fromXml (*xml);
    if (newTree.isValid())
        apvts.replaceState (newTree);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AuroraSustainProcessor();
}
