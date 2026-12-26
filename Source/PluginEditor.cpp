#include "PluginEditor.h"

using namespace aurora::ui;
using namespace aurora::params;
using aurora::control::MidiFunction;
using aurora::control::MidiMapper;

void AuroraSustainEditor::AdvancedDrawer::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xF2181C22));
    g.fillRoundedRectangle (b, 9.0f);
    g.setColour (Palette::kPadAccent.withAlpha (0.65f));
    g.drawRoundedRectangle (b.reduced (0.5f), 9.0f, 1.4f);

    g.setColour (Palette::kPadAccent);
    g.setFont (juce::Font (juce::FontOptions (12.5f).withStyle ("Bold")));
    g.drawText ("ADVANCED SETTINGS & MIDI FOOTSWITCH MAPPING", 18, 10, 420, 22, juce::Justification::centredLeft);

    g.setColour (Palette::kPanelBorder);
    g.drawVerticalLine (325, 42.0f, b.getBottom() - 16.0f);
}

void AuroraSustainEditor::AdvancedDrawer::resized()
{
    closeBtn.setBounds (getWidth() - 82, 10, 68, 24);

    // Left column: performance & secondary knobs
    int lx = 18;
    chLabel.setBounds (lx, 44, 100, 20);
    chBox.setBounds (lx + 104, 42, 180, 24);

    behLabel.setBounds (lx, 76, 100, 20);
    behBox.setBounds (lx + 104, 74, 180, 24);

    oneSwitchToggle.setBounds (lx, 108, 290, 24);
    echoOnPadToggle.setBounds (lx, 134, 290, 24);
    tempoSyncToggle.setBounds (lx, 160, 290, 24);

    if (! attackSkipKnob || ! sosSendKnob || ! movementKnob)
        return;

    attackSkipKnob->setBounds (lx, 202, 92, 104);
    sosSendKnob->setBounds (lx + 98, 202, 92, 104);
    movementKnob->setBounds (lx + 196, 202, 92, 104);

    // Right column: MIDI mapping table
    int rx = 342;
    int rowY = 44;
    const int rowH = 29;
    for (int i = 0; i < MidiMapper::kNumFunctions; ++i)
    {
        fnLabels[static_cast<size_t> (i)].setBounds (rx, rowY, 210, rowH - 4);
        bindLabels[static_cast<size_t> (i)].setBounds (rx + 216, rowY, 130, rowH - 4);
        learnButtons[static_cast<size_t> (i)].setBounds (rx + 354, rowY + 1, 78, rowH - 6);
        rowY += rowH;
    }

    resetMidiBtn.setBounds (rx, getHeight() - 40, 165, 26);
    saveGlobalBtn.setBounds (rx + 178, getHeight() - 40, 175, 26);
}

AuroraSustainEditor::AuroraSustainEditor (AuroraSustainProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    setLookAndFeel (&laf);

    addAndMakeVisible (content);

    auto& apvts = processor.getAPVTS();

    // Header presets
    const auto& presets = getFactoryPresets();
    for (int i = 0; i < static_cast<int> (presets.size()); ++i)
        presetBox.addItem (presets[static_cast<size_t> (i)].name, i + 1);
    presetBox.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification);
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0)
            processor.setCurrentProgram (idx);
    };
    prevPresetBtn.onClick = [this]
    {
        const int n = processor.getNumPrograms();
        const int next = (processor.getCurrentProgram() - 1 + n) % n;
        processor.setCurrentProgram (next);
        presetBox.setSelectedId (next + 1, juce::dontSendNotification);
    };
    nextPresetBtn.onClick = [this]
    {
        const int n = processor.getNumPrograms();
        const int next = (processor.getCurrentProgram() + 1) % n;
        processor.setCurrentProgram (next);
        presetBox.setSelectedId (next + 1, juce::dontSendNotification);
    };

    // Engine selector buttons
    auto setEngine = [this] (int eng)
    {
        if (auto* param = processor.getAPVTS().getParameter (kEngine))
            param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (eng)));
    };
    engineSosBtn.onClick    = [setEngine] { setEngine (kEngineClassicSos); };
    engineLoopBtn.onClick   = [setEngine] { setEngine (kEngineHoldLoop); };
    engineSmoothBtn.onClick = [setEngine] { setEngine (kEngineHoldSmooth); };

    advBtn.onClick = [this]
    {
        advVisible = ! advVisible;
        advDrawer.setVisible (advVisible);
        advBtn.setToggleState (advVisible, juce::dontSendNotification);
        if (advVisible)
            updateMidiTableLabels();
    };

    panicBtn.setColour (juce::TextButton::buttonColourId, juce::Colour (0xFF5A2222));
    panicBtn.setColour (juce::TextButton::textColourOffId, juce::Colour (0xFFFFD8D8));
    panicBtn.onClick = [this] { processor.triggerPanicFromUI(); };

    midiStatusLabel.setText (lastMidiText, juce::dontSendNotification);
    midiStatusLabel.setFont (juce::Font (juce::FontOptions (10.0f).withStyle ("Bold")));
    midiStatusLabel.setColour (juce::Label::textColourId, Palette::kTextMuted);
    midiStatusLabel.setJustificationType (juce::Justification::centredLeft);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &presetBox, &prevPresetBtn, &nextPresetBtn,
             &engineSosBtn, &engineLoopBtn, &engineSmoothBtn, &advBtn, &panicBtn, &midiStatusLabel })
        content.addAndMakeVisible (c);

    // LIVE SIGNAL knobs
    inputTrimKnob = std::make_unique<AuroraKnob> (apvts, kInputTrim,   "INPUT TRIM", Palette::kLiveAccent);
    compKnob      = std::make_unique<AuroraKnob> (apvts, kCompAmount,  "COMPRESSOR", Palette::kLiveAccent);
    boostKnob     = std::make_unique<AuroraKnob> (apvts, kBoostAmount, "WARM BOOST", Palette::kLiveAccent);
    liveLevelKnob = std::make_unique<AuroraKnob> (apvts, kLiveLevel,   "LIVE LEVEL", Palette::kLiveAccent);

    echoToggleBtn.setClickingTogglesState (true);
    echoToggleBtn.setColour (juce::TextButton::buttonOnColourId, Palette::kLiveAccent);
    echoToggleBtn.setColour (juce::TextButton::textColourOnId, juce::Colour (0xFF0E1818));
    echoToggleAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, kEchoOn, echoToggleBtn);

    tapBtn.onClick = [this] { processor.triggerTapTempoFromUI(); };

    echoTimeKnob     = std::make_unique<AuroraKnob> (apvts, kEchoTime,     "TIME",     Palette::kLiveAccent);
    echoFeedbackKnob = std::make_unique<AuroraKnob> (apvts, kEchoFeedback, "FEEDBACK", Palette::kLiveAccent);
    echoLevelKnob    = std::make_unique<AuroraKnob> (apvts, kEchoLevel,    "LEVEL",    Palette::kLiveAccent);
    echoToneKnob     = std::make_unique<AuroraKnob> (apvts, kEchoTone,     "TONE",     Palette::kLiveAccent);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             inputTrimKnob.get(), compKnob.get(), boostKnob.get(), liveLevelKnob.get(),
             &echoToggleBtn, &tapBtn,
             echoTimeKnob.get(), echoFeedbackKnob.get(), echoLevelKnob.get(), echoToneKnob.get() })
        content.addAndMakeVisible (c);

    // SUSTAINED SIGNAL panel
    waveformView.setSnapshot (&processor.getWaveformSnapshot());
    content.addAndMakeVisible (waveformView);

    captureBtn.onPressChanged = [this] (bool isDown) { processor.triggerCaptureFromUI (isDown); };
    captureBtn.onMidiLearn = [this] { startMidiLearn (MidiFunction::Capture); };
    content.addAndMakeVisible (captureBtn);

    releaseBtn.setColour (juce::TextButton::buttonColourId, juce::Colour (0xFF3A3128));
    releaseBtn.onClick = [this] { processor.triggerReleaseFromUI(); };
    content.addAndMakeVisible (releaseBtn);

    layerBtn.setClickingTogglesState (true);
    layerBtn.setColour (juce::TextButton::buttonOnColourId, Palette::kPadAccent);
    layerBtn.setColour (juce::TextButton::textColourOnId, juce::Colour (0xFF1A140E));
    layerAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, kLayerOn, layerBtn);
    content.addAndMakeVisible (layerBtn);

    undoBtn.onClick = [this] { processor.triggerUndoFromUI(); };
    content.addAndMakeVisible (undoBtn);

    // Engine knobs
    capLenKnob       = std::make_unique<AuroraKnob> (apvts, kCaptureLength, "CAPTURE LEN",  Palette::kPadAccent);
    swellInKnob      = std::make_unique<AuroraKnob> (apvts, kSwellIn,       "SWELL IN",     Palette::kPadAccent);
    changeTimeKnob   = std::make_unique<AuroraKnob> (apvts, kChangeTime,    "CHORD CHANGE", Palette::kPadAccent);
    releaseTimeKnob  = std::make_unique<AuroraKnob> (apvts, kReleaseTime,   "RELEASE",      Palette::kPadAccent);
    holdDecayKnob    = std::make_unique<AuroraKnob> (apvts, kHoldDecay,     "SUSTAIN",      Palette::kPadAccent);
    loopXfadeKnob    = std::make_unique<AuroraKnob> (apvts, kLoopXfade,     "LOOP XFADE",   Palette::kPadAccent);
    movementMainKnob = std::make_unique<AuroraKnob> (apvts, kMovement,      "MOVEMENT",     Palette::kPadAccent);
    sosTimeKnob      = std::make_unique<AuroraKnob> (apvts, kSosTime,       "SOS TIME",     Palette::kPadAccent);
    sosDecayKnob     = std::make_unique<AuroraKnob> (apvts, kSosDecay,      "SOS DECAY",    Palette::kPadAccent);
    sosSendMainKnob  = std::make_unique<AuroraKnob> (apvts, kSosSend,       "SOS SEND",     Palette::kPadAccent,
                                                     [this] { startMidiLearn (MidiFunction::SosSend); });
    smearKnob        = std::make_unique<AuroraKnob> (apvts, kSmear,         "SMEAR",        Palette::kPadAccent);

    for (auto* k : { capLenKnob.get(), swellInKnob.get(), changeTimeKnob.get(), releaseTimeKnob.get(),
                     holdDecayKnob.get(), loopXfadeKnob.get(), movementMainKnob.get(),
                     sosTimeKnob.get(), sosDecayKnob.get(), sosSendMainKnob.get(), smearKnob.get() })
        content.addAndMakeVisible (k);

    // Pad bus & Mix row
    padHpfKnob   = std::make_unique<AuroraKnob> (apvts, kPadHpf,     "PAD HPF",   Palette::kPadAccent);
    padLpfKnob   = std::make_unique<AuroraKnob> (apvts, kPadLpf,     "PAD LPF",   Palette::kPadAccent);
    padToneKnob  = std::make_unique<AuroraKnob> (apvts, kPadTone,    "PAD TONE",  Palette::kPadAccent);
    padWidthKnob = std::make_unique<AuroraKnob> (apvts, kPadWidth,   "WIDTH",     Palette::kPadAccent);
    padLevelKnob = std::make_unique<AuroraKnob> (apvts, kPadLevel,   "PAD LEVEL", Palette::kPadAccent,
                                                 [this] { startMidiLearn (MidiFunction::PadLevel); });
    mixKnob      = std::make_unique<AuroraKnob> (apvts, kMix,        "DRY / WET", juce::Colour (0xFFD7DEE8));
    outputKnob   = std::make_unique<AuroraKnob> (apvts, kOutputGain, "OUTPUT",    juce::Colour (0xFFD7DEE8));

    for (auto* k : { padHpfKnob.get(), padLpfKnob.get(), padToneKnob.get(), padWidthKnob.get(),
                     padLevelKnob.get(), mixKnob.get(), outputKnob.get() })
        content.addAndMakeVisible (k);

    // Setup Advanced Drawer
    advDrawer.owner = this;
    advDrawer.chLabel.setText ("MIDI Channel:", juce::dontSendNotification);
    advDrawer.chLabel.setColour (juce::Label::textColourId, Palette::kTextMuted);
    advDrawer.chBox.addItem ("Omni (All)", 1);
    for (int ch = 1; ch <= 16; ++ch)
        advDrawer.chBox.addItem ("Channel " + juce::String (ch), ch + 1);
    advDrawer.chBox.setSelectedId (processor.getMidiMapper().getGlobalChannel() + 1, juce::dontSendNotification);
    advDrawer.chBox.onChange = [this]
    {
        processor.getMidiMapper().setGlobalChannel (advDrawer.chBox.getSelectedId() - 1);
    };

    advDrawer.behLabel.setText ("Hold Behavior:", juce::dontSendNotification);
    advDrawer.behLabel.setColour (juce::Label::textColourId, Palette::kTextMuted);
    advDrawer.behBox.addItem ("Latch", 1);
    advDrawer.behBox.addItem ("Momentary", 2);
    advDrawer.behAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, kHoldBehavior, advDrawer.behBox);
    advDrawer.oneSwitchAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, kOneSwitchMode, advDrawer.oneSwitchToggle);
    advDrawer.echoOnPadAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, kEchoOnPad, advDrawer.echoOnPadToggle);
    advDrawer.tempoSyncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, kEchoTempoSync, advDrawer.tempoSyncToggle);

    advDrawer.attackSkipKnob = std::make_unique<AuroraKnob> (apvts, kAttackSkip, "ATTACK SKIP", Palette::kPadAccent);
    advDrawer.sosSendKnob    = std::make_unique<AuroraKnob> (apvts, kSosSend,    "SOS SEND",    Palette::kPadAccent,
                                                             [this] { startMidiLearn (MidiFunction::SosSend); });
    advDrawer.movementKnob   = std::make_unique<AuroraKnob> (apvts, kMovement,   "MOVEMENT",    Palette::kPadAccent);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &advDrawer.chLabel, &advDrawer.chBox,
             &advDrawer.behLabel, &advDrawer.behBox,
             &advDrawer.oneSwitchToggle, &advDrawer.echoOnPadToggle, &advDrawer.tempoSyncToggle,
             &advDrawer.resetMidiBtn, &advDrawer.saveGlobalBtn, &advDrawer.closeBtn,
             advDrawer.attackSkipKnob.get(), advDrawer.sosSendKnob.get(), advDrawer.movementKnob.get() })
        advDrawer.addAndMakeVisible (c);

    for (int i = 0; i < MidiMapper::kNumFunctions; ++i)
    {
        const auto fn = static_cast<MidiFunction> (i);
        auto& fnLbl = advDrawer.fnLabels[static_cast<size_t> (i)];
        auto& bindLbl = advDrawer.bindLabels[static_cast<size_t> (i)];
        auto& btn = advDrawer.learnButtons[static_cast<size_t> (i)];

        fnLbl.setText (MidiMapper::getFunctionName (fn), juce::dontSendNotification);
        fnLbl.setFont (juce::Font (juce::FontOptions (11.5f)));
        fnLbl.setColour (juce::Label::textColourId, Palette::kTextPrimary);

        bindLbl.setFont (juce::Font (juce::FontOptions (11.0f).withStyle ("Bold")));
        bindLbl.setColour (juce::Label::textColourId, Palette::kLiveAccent);

        btn.setButtonText ("Learn");
        btn.onClick = [this, fn] { startMidiLearn (fn); };

        advDrawer.addAndMakeVisible (fnLbl);
        advDrawer.addAndMakeVisible (bindLbl);
        advDrawer.addAndMakeVisible (btn);
    }

    advDrawer.resetMidiBtn.onClick = [this]
    {
        processor.getMidiMapper().loadFactoryDefaults();
        advDrawer.chBox.setSelectedId (1, juce::dontSendNotification);
        updateMidiTableLabels();
    };
    advDrawer.saveGlobalBtn.onClick = [this]
    {
        processor.getMidiMapper().saveGlobalDefault();
    };
    advDrawer.closeBtn.onClick = [this]
    {
        advVisible = false;
        advDrawer.setVisible (false);
        advBtn.setToggleState (false, juce::dontSendNotification);
    };

    content.addChildComponent (advDrawer);

    learnOverlay.onCancel = [this] { cancelMidiLearn(); };
    content.addChildComponent (learnOverlay);

    updateMidiTableLabels();
    updateEngineButtons();

    // Configure resizability ONLY after all child components/knobs are constructed,
    // because setResizeLimits() triggers resized() immediately when clamping from 0x0.
    setResizable (true, true);
    setResizeLimits (static_cast<int> (kBaseW * 0.75f), static_cast<int> (kBaseH * 0.75f),
                     kBaseW * 2, kBaseH * 2);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (static_cast<double> (kBaseW) / static_cast<double> (kBaseH));

    updateContextualKnobs();
    setSize (kBaseW, kBaseH);
    startTimerHz (30);
}

AuroraSustainEditor::~AuroraSustainEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void AuroraSustainEditor::startMidiLearn (MidiFunction fn)
{
    processor.getMidiMapper().startLearn (fn);
    learnOverlay.setTargetName (MidiMapper::getFunctionName (fn));
    learnOverlay.setVisible (true);
    learnOverlay.toFront (true);
}

void AuroraSustainEditor::cancelMidiLearn()
{
    processor.getMidiMapper().cancelLearn();
    learnOverlay.setVisible (false);
    updateMidiTableLabels();
}

bool AuroraSustainEditor::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && processor.getMidiMapper().isLearning())
    {
        cancelMidiLearn();
        return true;
    }
    return false;
}

void AuroraSustainEditor::updateMidiTableLabels()
{
    auto& mapper = processor.getMidiMapper();
    for (int i = 0; i < MidiMapper::kNumFunctions; ++i)
    {
        const auto fn = static_cast<MidiFunction> (i);
        advDrawer.bindLabels[static_cast<size_t> (i)].setText (
            MidiMapper::describeBinding (mapper.getBinding (fn)), juce::dontSendNotification);
    }
}

void AuroraSustainEditor::updateEngineButtons()
{
    const int eng = static_cast<int> (std::llround (processor.getAPVTS().getRawParameterValue (kEngine)->load()));
    auto style = [] (juce::TextButton& b, bool active, juce::Colour col)
    {
        b.setToggleState (active, juce::dontSendNotification);
        b.setColour (juce::TextButton::buttonOnColourId, col);
        b.setColour (juce::TextButton::textColourOnId, juce::Colour (0xFF14110D));
    };
    style (engineSosBtn,    eng == kEngineClassicSos, Palette::kPadAccent);
    style (engineLoopBtn,   eng == kEngineHoldLoop,   Palette::kPadAccent);
    style (engineSmoothBtn, eng == kEngineHoldSmooth, Palette::kPadAccent);
}

void AuroraSustainEditor::updateContextualKnobs()
{
    const int eng = static_cast<int> (std::llround (processor.getAPVTS().getRawParameterValue (kEngine)->load()));
    if (eng == lastDisplayedEngine)
        return;
    lastDisplayedEngine = eng;

    const bool isSos = (eng == kEngineClassicSos);
    const bool isLoop = (eng == kEngineHoldLoop);
    const bool isSmooth = (eng == kEngineHoldSmooth);

    capLenKnob->setVisible (isLoop || isSmooth);
    changeTimeKnob->setVisible (isLoop || isSmooth);
    holdDecayKnob->setVisible (isLoop || isSmooth);
    loopXfadeKnob->setVisible (isLoop);
    movementMainKnob->setVisible (isSmooth);

    sosTimeKnob->setVisible (isSos);
    sosDecayKnob->setVisible (isSos);
    sosSendMainKnob->setVisible (isSos);
    smearKnob->setVisible (isSos);

    layoutContent();
}

void AuroraSustainEditor::layoutContent()
{
    if (! inputTrimKnob || ! compKnob || ! boostKnob || ! liveLevelKnob
        || ! echoTimeKnob || ! echoFeedbackKnob || ! echoLevelKnob || ! echoToneKnob
        || ! capLenKnob || ! swellInKnob || ! changeTimeKnob || ! releaseTimeKnob
        || ! holdDecayKnob || ! loopXfadeKnob || ! movementMainKnob
        || ! sosTimeKnob || ! sosDecayKnob || ! sosSendMainKnob || ! smearKnob
        || ! padHpfKnob || ! padLpfKnob || ! padToneKnob || ! padWidthKnob
        || ! padLevelKnob || ! mixKnob || ! outputKnob)
    {
        return;
    }

    content.setBounds (0, 0, kBaseW, kBaseH);

    // Header
    prevPresetBtn.setBounds (214, 15, 24, 26);
    presetBox.setBounds (242, 15, 166, 26);
    nextPresetBtn.setBounds (412, 15, 24, 26);

    engineSosBtn.setBounds (458, 15, 96, 26);
    engineLoopBtn.setBounds (558, 15, 92, 26);
    engineSmoothBtn.setBounds (654, 15, 102, 26);

    midiStatusLabel.setBounds (782, 15, 96, 26);
    advBtn.setBounds (882, 15, 62, 26);
    panicBtn.setBounds (950, 15, 72, 26);

    // Live Signal panel (x=16..340)
    const int lTop = 104;
    inputTrimKnob->setBounds (28, lTop, 76, 102);
    compKnob->setBounds (106, lTop, 76, 102);
    boostKnob->setBounds (184, lTop, 76, 102);
    liveLevelKnob->setBounds (262, lTop, 72, 102);

    // Live Echo sub-panel
    echoToggleBtn.setBounds (34, 344, 112, 26);
    tapBtn.setBounds (156, 344, 72, 26);
    echoTimeKnob->setBounds (34, 384, 134, 106);
    echoFeedbackKnob->setBounds (186, 384, 134, 106);
    echoLevelKnob->setBounds (34, 498, 134, 106);
    echoToneKnob->setBounds (186, 498, 134, 106);

    // Sustained Signal panel (x=354..1024)
    waveformView.setBounds (370, 102, 638, 118);

    captureBtn.setBounds (370, 232, 240, 62);
    releaseBtn.setBounds (622, 236, 146, 54);
    layerBtn.setBounds (780, 236, 114, 54);
    undoBtn.setBounds (906, 236, 102, 54);

    // Row A: Engine-specific knobs (6 slots across 638px)
    const int rAx = 370;
    const int rAy = 310;
    const int rAw = 103;
    const int rAh = 104;
    const int gap = 4;

    const int eng = static_cast<int> (std::llround (processor.getAPVTS().getRawParameterValue (kEngine)->load()));
    if (eng == kEngineClassicSos)
    {
        sosTimeKnob->setBounds     (rAx + 0 * (rAw + gap), rAy, rAw, rAh);
        sosDecayKnob->setBounds    (rAx + 1 * (rAw + gap), rAy, rAw, rAh);
        sosSendMainKnob->setBounds (rAx + 2 * (rAw + gap), rAy, rAw, rAh);
        smearKnob->setBounds       (rAx + 3 * (rAw + gap), rAy, rAw, rAh);
        swellInKnob->setBounds     (rAx + 4 * (rAw + gap), rAy, rAw, rAh);
        releaseTimeKnob->setBounds (rAx + 5 * (rAw + gap), rAy, rAw, rAh);
    }
    else if (eng == kEngineHoldSmooth)
    {
        capLenKnob->setBounds       (rAx + 0 * (rAw + gap), rAy, rAw, rAh);
        movementMainKnob->setBounds (rAx + 1 * (rAw + gap), rAy, rAw, rAh);
        swellInKnob->setBounds      (rAx + 2 * (rAw + gap), rAy, rAw, rAh);
        changeTimeKnob->setBounds   (rAx + 3 * (rAw + gap), rAy, rAw, rAh);
        releaseTimeKnob->setBounds  (rAx + 4 * (rAw + gap), rAy, rAw, rAh);
        holdDecayKnob->setBounds    (rAx + 5 * (rAw + gap), rAy, rAw, rAh);
    }
    else
    {
        capLenKnob->setBounds      (rAx + 0 * (rAw + gap), rAy, rAw, rAh);
        swellInKnob->setBounds     (rAx + 1 * (rAw + gap), rAy, rAw, rAh);
        changeTimeKnob->setBounds  (rAx + 2 * (rAw + gap), rAy, rAw, rAh);
        releaseTimeKnob->setBounds (rAx + 3 * (rAw + gap), rAy, rAw, rAh);
        holdDecayKnob->setBounds   (rAx + 4 * (rAw + gap), rAy, rAw, rAh);
        loopXfadeKnob->setBounds   (rAx + 5 * (rAw + gap), rAy, rAw, rAh);
    }

    // Row B: Pad bus & Mix (7 slots across 638px)
    const int rBy = 434;
    const int rBw = 90;
    padHpfKnob->setBounds   (rAx + 0 * (rBw + 1), rBy, rBw, 102);
    padLpfKnob->setBounds   (rAx + 1 * (rBw + 1), rBy, rBw, 102);
    padToneKnob->setBounds  (rAx + 2 * (rBw + 1), rBy, rBw, 102);
    padWidthKnob->setBounds (rAx + 3 * (rBw + 1), rBy, rBw, 102);
    padLevelKnob->setBounds (rAx + 4 * (rBw + 1), rBy, rBw, 102);
    mixKnob->setBounds      (rAx + 5 * (rBw + 1), rBy, rBw, 102);
    outputKnob->setBounds   (rAx + 6 * (rBw + 1), rBy, rBw, 102);

    advDrawer.setBounds (120, 224, 800, 368);
    learnOverlay.setBounds (0, 0, kBaseW, kBaseH);
}

void AuroraSustainEditor::resized()
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    const float sx = static_cast<float> (w) / static_cast<float> (kBaseW);
    const float sy = static_cast<float> (h) / static_cast<float> (kBaseH);
    const float s = juce::jmax (0.1f, juce::jmin (sx, sy));
    content.setTransform (juce::AffineTransform::scale (s));
    layoutContent();
}

void AuroraSustainEditor::paint (juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    g.fillAll (Palette::kChassisBg);
    if (w <= 0 || h <= 0)
        return;

    const float sx = static_cast<float> (w) / static_cast<float> (kBaseW);
    const float sy = static_cast<float> (h) / static_cast<float> (kBaseH);
    const float s = juce::jmax (0.1f, juce::jmin (sx, sy));

    g.saveState();
    g.addTransform (juce::AffineTransform::scale (s));

    // Top rack header bar
    juce::ColourGradient hdrGrad (juce::Colour (0xFF21262D), 0.0f, 0.0f,
                                  juce::Colour (0xFF15191E), 0.0f, 56.0f, false);
    g.setGradientFill (hdrGrad);
    g.fillRect (0, 0, kBaseW, 56);
    g.setColour (Palette::kPanelBorder);
    g.drawHorizontalLine (56, 0.0f, static_cast<float> (kBaseW));

    // Rack wordmark
    g.setColour (Palette::kPadAccent);
    g.fillEllipse (18.0f, 22.0f, 11.0f, 11.0f);
    g.setColour (Palette::kPadAccent.withAlpha (0.28f));
    g.fillEllipse (14.0f, 18.0f, 19.0f, 19.0f);
    g.setColour (Palette::kTextPrimary);
    g.setFont (juce::Font (juce::FontOptions (17.0f).withStyle ("Bold")));
    g.drawText ("AURORA SUSTAIN", 36, 12, 174, 32, juce::Justification::centredLeft);

    // MIDI activity LED
    const float ledCx = 770.0f;
    const float ledCy = 28.0f;
    if (midiLedAlpha > 0.05f)
    {
        g.setColour (Palette::kLampGreen.withAlpha (midiLedAlpha * 0.45f));
        g.fillEllipse (ledCx - 9.0f, ledCy - 9.0f, 18.0f, 18.0f);
    }
    g.setColour (juce::Colour (0xFF273035).interpolatedWith (Palette::kLampGreen, midiLedAlpha));
    g.fillEllipse (ledCx - 4.5f, ledCy - 4.5f, 9.0f, 9.0f);

    // Left Panel: LIVE SIGNAL
    juce::Rectangle<float> liveRect (16.0f, 68.0f, 324.0f, 554.0f);
    g.setColour (Palette::kPanelLive);
    g.fillRoundedRectangle (liveRect, 8.0f);
    g.setColour (Palette::kLiveAccentDim);
    g.drawRoundedRectangle (liveRect, 8.0f, 1.4f);

    g.setColour (Palette::kLiveAccent);
    g.setFont (juce::Font (juce::FontOptions (12.0f).withStyle ("Bold")));
    g.drawText ("LIVE SIGNAL", 30, 76, 140, 20, juce::Justification::centredLeft);
    g.drawHorizontalLine (96, 28.0f, 328.0f);

    // Live Echo sub-panel
    juce::Rectangle<float> echoRect (26.0f, 314.0f, 304.0f, 298.0f);
    g.setColour (juce::Colour (0xFF131A1D));
    g.fillRoundedRectangle (echoRect, 7.0f);
    g.setColour (Palette::kLiveAccentDim.withAlpha (0.85f));
    g.drawRoundedRectangle (echoRect, 7.0f, 1.0f);
    g.setColour (Palette::kLiveAccent.withAlpha (0.85f));
    g.setFont (juce::Font (juce::FontOptions (11.0f).withStyle ("Bold")));
    g.drawText ("LIVE ECHO (370 MS DEFAULT)", 36, 320, 220, 18, juce::Justification::centredLeft);

    // Live Input peak meter bar
    const float inMeter = juce::jlimit (0.0f, 1.0f, processor.getInputMeterLevel());
    g.setColour (juce::Colour (0xFF0C1114));
    g.fillRoundedRectangle (184.0f, 82.0f, 142.0f, 8.0f, 3.0f);
    g.setColour (Palette::kLiveAccent);
    g.fillRoundedRectangle (184.0f, 82.0f, 142.0f * inMeter, 8.0f, 3.0f);

    // Right Panel: SUSTAINED SIGNAL
    juce::Rectangle<float> susRect (354.0f, 68.0f, 670.0f, 554.0f);
    g.setColour (Palette::kPanelSustain);
    g.fillRoundedRectangle (susRect, 8.0f);
    g.setColour (Palette::kPadAccentDim);
    g.drawRoundedRectangle (susRect, 8.0f, 1.4f);

    g.setColour (Palette::kPadAccent);
    g.setFont (juce::Font (juce::FontOptions (12.0f).withStyle ("Bold")));
    g.drawText ("SUSTAINED SIGNAL", 370, 76, 180, 20, juce::Justification::centredLeft);
    g.drawHorizontalLine (96, 370.0f, 1008.0f);

    // Sustained Pad meter + Master Output meter
    const float padMeter = juce::jlimit (0.0f, 1.0f, processor.getPadMeterLevel());
    const float outMeter = juce::jlimit (0.0f, 1.0f, processor.getOutputMeterLevel());
    g.setColour (juce::Colour (0xFF0F0D0B));
    g.fillRoundedRectangle (730.0f, 82.0f, 128.0f, 8.0f, 3.0f);
    g.setColour (Palette::kPadAccent);
    g.fillRoundedRectangle (730.0f, 82.0f, 128.0f * padMeter, 8.0f, 3.0f);

    g.setColour (juce::Colour (0xFF0F0D0B));
    g.fillRoundedRectangle (874.0f, 82.0f, 134.0f, 8.0f, 3.0f);
    g.setColour (outMeter > 0.92f ? Palette::kDangerRed : Palette::kLampGreen);
    g.fillRoundedRectangle (874.0f, 82.0f, 134.0f * outMeter, 8.0f, 3.0f);

    // Mixer divider line
    g.setColour (Palette::kPadAccentDim.withAlpha (0.6f));
    g.drawHorizontalLine (424, 370.0f, 1008.0f);

    // Footer status strip inside Sustained panel
    g.setColour (Palette::kTextMuted);
    g.setFont (juce::Font (juce::FontOptions (10.5f)));
    const juce::String statusLine =
        "SR: " + juce::String (processor.getCurrentSampleRate() * 0.001, 1) + " kHz   |   "
        "ZERO LIVE LATENCY   |   DEFAULT MIDI: CC80 CAP / CC81 REL / CC11 SOS SEND   |   "
        "RIGHT-CLICK FOR MIDI LEARN";
    g.drawText (statusLine, 370, 560, 638, 22, juce::Justification::centredLeft);

    if (srNoticeAlpha > 0.05f)
    {
        g.setColour (Palette::kPadAccent.withAlpha (srNoticeAlpha));
        g.setFont (juce::Font (juce::FontOptions (11.0f).withStyle ("Bold")));
        g.drawText ("SAMPLE RATE CHANGED - BUFFERS CLEARED SAFELY", 370, 586, 638, 20, juce::Justification::centredLeft);
    }

    // Subtle brushed corner screws
    auto drawScrew = [&g] (float cx, float cy)
    {
        g.setColour (juce::Colour (0xFF3A414A));
        g.fillEllipse (cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
        g.setColour (juce::Colour (0xFF1A1E24));
        g.drawLine (cx - 2.5f, cy - 1.5f, cx + 2.5f, cy + 1.5f, 1.0f);
    };
    drawScrew (9.0f, 63.0f);
    drawScrew (kBaseW - 9.0f, 63.0f);
    drawScrew (9.0f, kBaseH - 9.0f);
    drawScrew (kBaseW - 9.0f, kBaseH - 9.0f);

    g.restoreState();
}

void AuroraSustainEditor::timerCallback()
{
    animPhase += 1.0f / 30.0f;

    // Safely flush MIDI-triggered parameter toggles on the message thread
    processor.flushPendingHostParamUpdates();

    // Update engine selector & contextual knobs
    updateEngineButtons();
    updateContextualKnobs();

    // Capture button lamp state
    const int eng = static_cast<int> (std::llround (processor.getAPVTS().getRawParameterValue (kEngine)->load()));
    captureBtn.setVisualState (processor.getSustainState(), animPhase, eng == kEngineClassicSos);

    // Check MIDI activity LED & last message
    const auto info = processor.getMidiMapper().getLastActivity();
    if (info.counter != lastMidiCounter)
    {
        lastMidiCounter = info.counter;
        midiLedAlpha = 1.0f;
        if (info.type == 1)
            lastMidiText = "CC " + juce::String (info.num) + " = " + juce::String (info.val);
        else if (info.type == 2)
            lastMidiText = "N+ " + juce::String (info.num) + " v" + juce::String (info.val);
        else if (info.type == 3)
            lastMidiText = "N- " + juce::String (info.num);
        midiStatusLabel.setText (lastMidiText, juce::dontSendNotification);
    }
    else
    {
        midiLedAlpha *= 0.88f;
    }

    // Complete MIDI Learn overlay automatically when message captured
    if (processor.getMidiMapper().consumeLearnCompleted())
    {
        learnOverlay.setVisible (false);
        updateMidiTableLabels();
    }

    // No-signal flash & SR change notice
    if (processor.consumeNoSignalFlash())
        noSignalAlpha = 1.0f;
    else
        noSignalAlpha *= 0.94f;

    if (processor.consumeSampleRateNotice())
        srNoticeAlpha = 1.0f;
    else
        srNoticeAlpha *= 0.97f;

    waveformView.setAnimPhase (animPhase);
    waveformView.setNoSignalFlash (noSignalAlpha);
    repaint();
}
