#pragma once

#include "LookAndFeel.h"
#include "../control/StateMachine.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::ui
{

// Large illuminated hardware footswitch/rack button with lamp states:
// Idle (dim), Capturing (blinking amber), Holding (solid emerald/amber), Releasing (fading)
class CaptureButton final : public juce::Component
{
public:
    std::function<void (bool isDown)> onPressChanged;
    std::function<void()> onMidiLearn;

    void setVisualState (aurora::control::SustainState st, float phase, bool isSosMode)
    {
        state = st;
        animPhase = phase;
        sosMode = isSosMode;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (3.0f);

        juce::Colour lampCol (0xFF3A342C);
        juce::String subText = sosMode ? "AUTO-SWELL" : "READY";
        float glowAlpha = 0.0f;

        switch (state)
        {
            case aurora::control::SustainState::Idle:
                lampCol = juce::Colour (0xFF474036);
                subText = sosMode ? "PRESS + STRUM" : "READY";
                glowAlpha = 0.0f;
                break;
            case aurora::control::SustainState::Capturing:
                lampCol = Palette::kPadAccent;
                subText = "CAPTURING...";
                glowAlpha = 0.25f + 0.65f * (0.5f + 0.5f * std::sin (animPhase * 12.0f));
                break;
            case aurora::control::SustainState::Holding:
            case aurora::control::SustainState::Replacing:
            case aurora::control::SustainState::Layering:
                lampCol = Palette::kLampGreen;
                subText = (state == aurora::control::SustainState::Layering) ? "LAYERING"
                        : (state == aurora::control::SustainState::Replacing) ? "CHANGING"
                        : "HOLDING";
                glowAlpha = 0.70f;
                break;
            case aurora::control::SustainState::Releasing:
                lampCol = Palette::kPadAccent.darker (0.15f);
                subText = "RELEASING";
                glowAlpha = 0.15f + 0.35f * (0.5f + 0.5f * std::sin (animPhase * 4.0f));
                break;
        }

        // Outer halo glow when illuminated
        if (glowAlpha > 0.05f)
        {
            g.setColour (lampCol.withAlpha (glowAlpha * 0.28f));
            g.fillRoundedRectangle (b.expanded (3.0f), 11.0f);
        }

        // Brushed hardware switch bezel
        juce::ColourGradient bezelGrad (isDown ? juce::Colour (0xFF28221B) : juce::Colour (0xFF3E352B),
                                        b.getX(), b.getY(),
                                        isDown ? juce::Colour (0xFF1A1611) : juce::Colour (0xFF211C16),
                                        b.getX(), b.getBottom(), false);
        g.setGradientFill (bezelGrad);
        g.fillRoundedRectangle (b, 9.0f);

        g.setColour (glowAlpha > 0.1f ? lampCol.withAlpha (0.85f) : Palette::kPadAccentDim);
        g.drawRoundedRectangle (b, 9.0f, isHovered ? 2.0f : 1.4f);

        // Illuminated top jewel lamp
        const float lampR = 6.5f;
        const float lampCx = b.getX() + 18.0f;
        const float lampCy = b.getCentreY();
        if (glowAlpha > 0.05f)
        {
            g.setColour (lampCol.withAlpha (glowAlpha * 0.45f));
            g.fillEllipse (lampCx - lampR * 1.9f, lampCy - lampR * 1.9f, lampR * 3.8f, lampR * 3.8f);
        }
        g.setColour (lampCol);
        g.fillEllipse (lampCx - lampR, lampCy - lampR, lampR * 2.0f, lampR * 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.35f + glowAlpha * 0.3f));
        g.fillEllipse (lampCx - lampR * 0.45f, lampCy - lampR * 0.5f, lampR * 0.7f, lampR * 0.55f);

        // Labels
        auto textArea = b.withTrimmedLeft (34.0f).withTrimmedRight (10.0f);
        g.setColour (Palette::kTextPrimary);
        g.setFont (juce::Font (juce::FontOptions (15.5f).withStyle ("Bold")));
        g.drawText ("CAPTURE", textArea.withTrimmedBottom (14.0f), juce::Justification::centredLeft);

        g.setColour (glowAlpha > 0.1f ? lampCol.brighter (0.3f) : Palette::kTextMuted);
        g.setFont (juce::Font (juce::FontOptions (10.5f).withStyle ("Bold")));
        g.drawText (subText, textArea.withTrimmedTop (18.0f), juce::Justification::centredLeft);
    }

    void mouseEnter (const juce::MouseEvent&) override { isHovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { isHovered = false; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && onMidiLearn)
        {
            juce::PopupMenu m;
            m.addItem (1, "MIDI Learn Capture...");
            m.showMenuAsync (juce::PopupMenu::Options(), [this] (int r)
            {
                if (r == 1 && onMidiLearn)
                    onMidiLearn();
            });
            return;
        }
        isDown = true;
        if (onPressChanged)
            onPressChanged (true);
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        if (isDown)
        {
            isDown = false;
            if (onPressChanged)
                onPressChanged (false);
            repaint();
        }
    }

private:
    aurora::control::SustainState state = aurora::control::SustainState::Idle;
    float animPhase = 0.0f;
    bool sosMode = false;
    bool isHovered = false;
    bool isDown = false;
};

} // namespace aurora::ui
