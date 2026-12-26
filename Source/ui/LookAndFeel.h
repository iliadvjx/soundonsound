#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::ui
{

// Premium dark vintage rack color palette
namespace Palette
{
    inline const juce::Colour kChassisBg     { 0xFF14171B };
    inline const juce::Colour kPanelDark     { 0xFF1B1F25 };
    inline const juce::Colour kPanelLive     { 0xFF172024 };
    inline const juce::Colour kPanelSustain  { 0xFF211C17 };
    inline const juce::Colour kPanelBorder   { 0xFF343B45 };
    inline const juce::Colour kLiveAccent    { 0xFF4CC9C0 }; // Cool vintage teal
    inline const juce::Colour kLiveAccentDim { 0xFF235654 };
    inline const juce::Colour kPadAccent     { 0xFFE8A44C }; // Warm tube amber/gold
    inline const juce::Colour kPadAccentDim  { 0xFF5D4221 };
    inline const juce::Colour kTextPrimary   { 0xFFECEFF3 };
    inline const juce::Colour kTextMuted     { 0xFF8C96A5 };
    inline const juce::Colour kLampGreen     { 0xFF4BE082 };
    inline const juce::Colour kDangerRed     { 0xFFE05252 };
    inline const juce::Colour kKnobCap       { 0xFF232830 };
    inline const juce::Colour kKnobRim       { 0xFF454E5B };
}

class AuroraLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    AuroraLookAndFeel();

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider& slider) override;

    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    void drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox& box) override;

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
};

} // namespace aurora::ui
