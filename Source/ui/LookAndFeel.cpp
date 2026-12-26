#include "LookAndFeel.h"

namespace aurora::ui
{

AuroraLookAndFeel::AuroraLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Palette::kChassisBg);
    setColour (juce::Label::textColourId, Palette::kTextPrimary);
    setColour (juce::ComboBox::backgroundColourId, Palette::kPanelDark);
    setColour (juce::ComboBox::textColourId, Palette::kTextPrimary);
    setColour (juce::ComboBox::outlineColourId, Palette::kPanelBorder);
    setColour (juce::ComboBox::arrowColourId, Palette::kPadAccent);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xFF1D2229));
    setColour (juce::PopupMenu::textColourId, Palette::kTextPrimary);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Palette::kPadAccentDim);
    setColour (juce::PopupMenu::highlightedTextColourId, Palette::kTextPrimary);
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xFF252B34));
    setColour (juce::TextButton::buttonOnColourId, Palette::kPadAccent);
    setColour (juce::TextButton::textColourOffId, Palette::kTextPrimary);
    setColour (juce::TextButton::textColourOnId, juce::Colour (0xFF15120E));
    setColour (juce::ToggleButton::textColourId, Palette::kTextPrimary);
    setColour (juce::ToggleButton::tickColourId, Palette::kPadAccent);
    setColour (juce::ToggleButton::tickDisabledColourId, Palette::kPanelBorder);
}

void AuroraLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                          float sliderPos, float rotaryStartAngle,
                                          float rotaryEndAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float> (static_cast<float> (x), static_cast<float> (y),
                                                static_cast<float> (width), static_cast<float> (height)).reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float arcRadius = radius - 3.0f;
    const float toAngle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);

    // Track arc
    juce::Path track;
    track.addCentredArc (cx, cy, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (juce::Colour (0xFF0E1115));
    g.strokePath (track, juce::PathStrokeType (4.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active value arc
    if (sliderPos > 0.001f)
    {
        juce::Path valArc;
        valArc.addCentredArc (cx, cy, arcRadius, arcRadius, 0.0f, rotaryStartAngle, toAngle, true);
        g.setColour (accent.withAlpha (0.30f));
        g.strokePath (valArc, juce::PathStrokeType (6.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (accent);
        g.strokePath (valArc, juce::PathStrokeType (3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Drop shadow beneath knob cap
    const float capR = juce::jmax (8.0f, radius - 9.0f);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillEllipse (cx - capR, cy - capR + 2.0f, capR * 2.0f, capR * 2.0f);

    // Machined metallic rotary cap
    juce::ColourGradient grad (juce::Colour (0xFF39414C), cx - capR * 0.45f, cy - capR * 0.55f,
                               juce::Colour (0xFF171B20), cx + capR * 0.5f, cy + capR * 0.6f, false);
    g.setGradientFill (grad);
    g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

    // Outer metallic bevel ring
    g.setColour (Palette::kKnobRim.withAlpha (0.85f));
    g.drawEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 1.2f);

    // Inner subtle brushed groove
    const float innerR = capR * 0.72f;
    g.setColour (juce::Colours::white.withAlpha (0.04f));
    g.drawEllipse (cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f, 1.0f);

    // Indicator needle
    juce::Path needle;
    const float nLen = capR * 0.68f;
    needle.addRoundedRectangle (-1.4f, -capR + 2.8f, 2.8f, nLen * 0.58f, 1.2f);
    needle.applyTransform (juce::AffineTransform::rotation (toAngle).translated (cx, cy));
    g.setColour (accent.brighter (0.25f));
    g.fillPath (needle);
}

void AuroraLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                              const juce::Colour& backgroundColour,
                                              bool shouldDrawButtonAsHighlighted,
                                              bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (0.8f);
    auto col = backgroundColour;
    if (shouldDrawButtonAsDown)
        col = col.darker (0.2f);
    else if (shouldDrawButtonAsHighlighted)
        col = col.brighter (0.12f);

    g.setColour (col);
    g.fillRoundedRectangle (bounds, 5.0f);

    const auto border = button.getToggleState()
                            ? col.brighter (0.35f)
                            : Palette::kPanelBorder;
    g.setColour (border);
    g.drawRoundedRectangle (bounds, 5.0f, 1.0f);
}

void AuroraLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool,
                                      int buttonX, int buttonY, int buttonW, int buttonH,
                                      juce::ComboBox& box)
{
    auto bounds = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height)).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (bounds, 4.5f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (bounds, 4.5f, 1.0f);

    const float cx = static_cast<float> (buttonX + buttonW / 2);
    const float cy = static_cast<float> (buttonY + buttonH / 2);
    juce::Path arrow;
    arrow.startNewSubPath (cx - 4.0f, cy - 2.0f);
    arrow.lineTo (cx, cy + 2.5f);
    arrow.lineTo (cx + 4.0f, cy - 2.0f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.strokePath (arrow, juce::PathStrokeType (1.6f));
}

juce::Font AuroraLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return juce::Font (juce::FontOptions (juce::jlimit (10.0f, 13.5f, static_cast<float> (buttonHeight) * 0.44f))
                           .withStyle ("Bold"));
}

juce::Font AuroraLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return juce::Font (juce::FontOptions (12.5f));
}

} // namespace aurora::ui
