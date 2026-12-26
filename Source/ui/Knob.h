#pragma once

#include "LookAndFeel.h"
#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::ui
{

// Tactile labeled rotary knob with Shift fine adjust, double-click reset,
// value readout, and optional right-click MIDI Learn hook.
class AuroraKnob final : public juce::Component
{
public:
    AuroraKnob (juce::AudioProcessorValueTreeState& apvts,
                const juce::String& paramId,
                const juce::String& titleText,
                juce::Colour accentColour,
                std::function<void()> onMidiLearn = nullptr)
        : title (titleText), accent (accentColour), learnCallback (std::move (onMidiLearn))
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        slider.setVelocityBasedMode (false);
        slider.setMouseDragSensitivity (180);
        slider.setPopupDisplayEnabled (false, false, nullptr);

        if (auto* param = apvts.getParameter (paramId))
        {
            slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
        }

        attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, paramId, slider);

        // Add right-click menu on slider overlay using a lightweight mouse listener
        slider.addMouseListener (&contextListener, false);
        contextListener.owner = this;
        contextListener.apvtsPtr = &apvts;
        contextListener.paramId = paramId;

        valueLabel.setJustificationType (juce::Justification::centred);
        valueLabel.setColour (juce::Label::textColourId, accent.brighter (0.18f));
        valueLabel.setFont (juce::Font (juce::FontOptions (11.0f)));

        titleLabel.setText (title, juce::dontSendNotification);
        titleLabel.setJustificationType (juce::Justification::centred);
        titleLabel.setColour (juce::Label::textColourId, Palette::kTextMuted);
        titleLabel.setFont (juce::Font (juce::FontOptions (10.5f).withStyle ("Bold")));

        slider.onValueChange = [this, &apvts, paramId]
        {
            if (auto* p = apvts.getParameter (paramId))
                valueLabel.setText (p->getCurrentValueAsText(), juce::dontSendNotification);
        };

        if (auto* p = apvts.getParameter (paramId))
            valueLabel.setText (p->getCurrentValueAsText(), juce::dontSendNotification);

        addAndMakeVisible (titleLabel);
        addAndMakeVisible (slider);
        addAndMakeVisible (valueLabel);
    }

    ~AuroraKnob() override
    {
        slider.removeMouseListener (&contextListener);
    }

    void setTitle (const juce::String& newTitle)
    {
        title = newTitle;
        titleLabel.setText (newTitle, juce::dontSendNotification);
    }

    void refreshReadout (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        if (auto* p = apvts.getParameter (paramId))
            valueLabel.setText (p->getCurrentValueAsText(), juce::dontSendNotification);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        titleLabel.setBounds (b.removeFromTop (15));
        valueLabel.setBounds (b.removeFromBottom (15));
        slider.setBounds (b);
    }

private:
    struct ContextListener final : public juce::MouseListener
    {
        AuroraKnob* owner = nullptr;
        juce::AudioProcessorValueTreeState* apvtsPtr = nullptr;
        juce::String paramId;

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && owner != nullptr && apvtsPtr != nullptr)
            {
                juce::PopupMenu menu;
                menu.addItem (1, "Reset to Default");
                if (owner->learnCallback)
                    menu.addItem (2, "MIDI Learn...");
                juce::Component::SafePointer<AuroraKnob> safeOwner (owner);
                auto* apvts = apvtsPtr;
                const auto pid = paramId;
                menu.showMenuAsync (juce::PopupMenu::Options(), [safeOwner, apvts, pid] (int res)
                {
                    if (safeOwner == nullptr)
                        return;
                    if (res == 1 && apvts != nullptr)
                    {
                        if (auto* p = apvts->getParameter (pid))
                            p->setValueNotifyingHost (p->getDefaultValue());
                    }
                    else if (res == 2 && safeOwner->learnCallback)
                    {
                        safeOwner->learnCallback();
                    }
                });
            }
        }
    };

    juce::String title;
    juce::Colour accent;
    std::function<void()> learnCallback;
    juce::Slider slider;
    juce::Label titleLabel;
    juce::Label valueLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    ContextListener contextListener;
};

} // namespace aurora::ui
