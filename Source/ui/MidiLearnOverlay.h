#pragma once

#include "LookAndFeel.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::ui
{

// Clean translucent floating prompt shown while MIDI Learn is listening
class MidiLearnOverlay final : public juce::Component
{
public:
    std::function<void()> onCancel;

    MidiLearnOverlay()
    {
        cancelBtn.setButtonText ("Cancel");
        cancelBtn.onClick = [this]
        {
            if (onCancel)
                onCancel();
        };
        addAndMakeVisible (cancelBtn);
        setInterceptsMouseClicks (true, true);
    }

    void setTargetName (const juce::String& name)
    {
        targetName = name;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.58f));
        g.fillRect (b);

        auto card = b.withSizeKeepingCentre (420.0f, 130.0f);
        g.setColour (juce::Colour (0xFF1E232A));
        g.fillRoundedRectangle (card, 10.0f);
        g.setColour (Palette::kPadAccent);
        g.drawRoundedRectangle (card, 10.0f, 2.0f);

        g.setColour (Palette::kPadAccent);
        g.setFont (juce::Font (juce::FontOptions (15.0f).withStyle ("Bold")));
        g.drawText ("MIDI LEARN ACTIVE", card.withTrimmedTop (18.0f).withHeight (24.0f), juce::Justification::centred);

        g.setColour (Palette::kTextPrimary);
        g.setFont (juce::Font (juce::FontOptions (12.5f)));
        g.drawText ("Press footswitch or move pedal for: " + targetName,
                    card.withTrimmedTop (48.0f).withHeight (24.0f).reduced (16.0f, 0.0f),
                    juce::Justification::centred);
    }

    void resized() override
    {
        auto card = getLocalBounds().withSizeKeepingCentre (420, 130);
        cancelBtn.setBounds (card.getCentreX() - 48, card.getBottom() - 42, 96, 28);
    }

private:
    juce::String targetName;
    juce::TextButton cancelBtn;
};

} // namespace aurora::ui
