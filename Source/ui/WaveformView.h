#pragma once

#include "LookAndFeel.h"
#include "../Parameters.h"
#include "../dsp/DspCommon.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::ui
{

// Lock-free waveform / loop / SOS cycle visualizer
class WaveformView final : public juce::Component
{
public:
    void setSnapshot (const aurora::dsp::WaveformSnapshot* snap) noexcept
    {
        snapshot = snap;
    }

    void setNoSignalFlash (float alpha) noexcept
    {
        noSignalAlpha = alpha;
        repaint();
    }

    void setAnimPhase (float p) noexcept
    {
        animPhase = p;
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.0f);

        // Recessed glass CRT-style screen background
        g.setColour (juce::Colour (0xFF0C0F12));
        g.fillRoundedRectangle (b, 7.0f);
        g.setColour (Palette::kPanelBorder);
        g.drawRoundedRectangle (b, 7.0f, 1.0f);

        // Subtle horizontal scope gridlines
        g.setColour (juce::Colours::white.withAlpha (0.04f));
        g.drawHorizontalLine (static_cast<int> (b.getCentreY()), b.getX() + 4.0f, b.getRight() - 4.0f);
        g.drawHorizontalLine (static_cast<int> (b.getY() + b.getHeight() * 0.25f), b.getX() + 4.0f, b.getRight() - 4.0f);
        g.drawHorizontalLine (static_cast<int> (b.getY() + b.getHeight() * 0.75f), b.getX() + 4.0f, b.getRight() - 4.0f);

        const auto inner = b.reduced (10.0f, 8.0f);
        if (snapshot == nullptr)
            return;

        const int mode = snapshot->engineMode.load (std::memory_order_relaxed);
        const bool hasContent = snapshot->hasContent.load (std::memory_order_relaxed);
        const int layers = snapshot->activeLayers.load (std::memory_order_relaxed);

        if (mode == aurora::params::kEngineClassicSos)
        {
            // Classic SOS mode: show delay cycle progress, send pedal meter, and remaining decay
            const float cycle = snapshot->playheadNorm.load (std::memory_order_relaxed);
            const float decay = snapshot->sosDecayNorm.load (std::memory_order_relaxed);
            const float send = snapshot->sosSendNorm.load (std::memory_order_relaxed);

            g.setColour (Palette::kTextMuted);
            g.setFont (juce::Font (juce::FontOptions (11.0f).withStyle ("Bold")));
            g.drawText ("CLASSIC SOS DELAY CYCLE", inner.withHeight (16.0f), juce::Justification::centredLeft);

            // Cycle bar
            auto bar = inner.withTrimmedTop (26.0f).withHeight (20.0f);
            g.setColour (juce::Colour (0xFF1A2027));
            g.fillRoundedRectangle (bar, 4.0f);
            g.setColour (Palette::kPadAccent.withAlpha (0.28f));
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * cycle), 4.0f);
            const float headX = bar.getX() + bar.getWidth() * cycle;
            g.setColour (Palette::kPadAccent.brighter (0.2f));
            g.fillRect (headX - 1.5f, bar.getY() - 2.0f, 3.0f, bar.getHeight() + 4.0f);

            // Remaining decay meter
            auto decBar = inner.withTrimmedTop (56.0f).withHeight (12.0f);
            g.setColour (juce::Colour (0xFF1A2027));
            g.fillRoundedRectangle (decBar, 3.0f);
            g.setColour (Palette::kLampGreen.withAlpha (0.85f));
            g.fillRoundedRectangle (decBar.withWidth (decBar.getWidth() * juce::jlimit (0.0f, 1.0f, decay)), 3.0f);

            // Send pedal meter
            auto sendBar = inner.withTrimmedTop (76.0f).withHeight (8.0f);
            g.setColour (juce::Colour (0xFF1A2027));
            g.fillRoundedRectangle (sendBar, 2.5f);
            g.setColour (Palette::kLiveAccent);
            g.fillRoundedRectangle (sendBar.withWidth (sendBar.getWidth() * juce::jlimit (0.0f, 1.0f, send)), 2.5f);

            g.setColour (Palette::kTextMuted);
            g.setFont (juce::Font (juce::FontOptions (10.0f)));
            g.drawText ("DECAY ENERGY / PEDAL SEND (TEAL)", inner.removeFromBottom (14.0f), juce::Justification::centredLeft);
        }
        else if (mode == aurora::params::kEngineHoldSmooth)
        {
            // Smooth spectral freeze visualizer
            const int numBars = 48;
            const float bw = inner.getWidth() / static_cast<float> (numBars);
            const float midY = inner.getCentreY();
            for (int i = 0; i < numBars; ++i)
            {
                const float norm = static_cast<float> (i) / static_cast<float> (numBars);
                const float wave = 0.5f + 0.5f * std::sin (animPhase * (1.2f + norm * 2.0f) + norm * 9.0f);
                const float amp = hasContent ? (0.18f + 0.62f * wave * (1.0f - 0.45f * std::abs (norm - 0.45f))) : 0.04f;
                const float h = amp * inner.getHeight() * 0.85f;
                g.setColour (hasContent ? Palette::kPadAccent.interpolatedWith (Palette::kLiveAccent, norm * 0.45f).withAlpha (0.8f)
                                        : Palette::kPanelBorder.withAlpha (0.35f));
                g.fillRoundedRectangle (inner.getX() + i * bw + 1.0f, midY - h * 0.5f, juce::jmax (1.5f, bw - 2.0f), h, 1.5f);
            }
            g.setColour (Palette::kTextMuted);
            g.setFont (juce::Font (juce::FontOptions (10.5f).withStyle ("Bold")));
            g.drawText (hasContent ? "SPECTRAL FREEZE ACTIVE  |  LAYERS: " + juce::String (layers)
                                   : "HOLD SMOOTH  |  NO CHORD CAPTURED",
                        inner.withHeight (16.0f), juce::Justification::centredLeft);
        }
        else
        {
            // Hold Loop waveform peaks + loop bounds + crossfade region + playhead
            if (! hasContent)
            {
                g.setColour (Palette::kTextMuted.withAlpha (0.75f));
                g.setFont (juce::Font (juce::FontOptions (12.0f).withStyle ("Bold")));
                g.drawText ("STRUM A CHORD  ->  PRESS CAPTURE", inner, juce::Justification::centred);
            }
            else
            {
                const float lStart = snapshot->loopStartNorm.load (std::memory_order_relaxed);
                const float lEnd = snapshot->loopEndNorm.load (std::memory_order_relaxed);
                const float xf = snapshot->xfadeNorm.load (std::memory_order_relaxed);
                const float ph = snapshot->playheadNorm.load (std::memory_order_relaxed);

                // Shaded loop region
                const float xStart = inner.getX() + lStart * inner.getWidth();
                const float xEnd = inner.getX() + lEnd * inner.getWidth();
                g.setColour (Palette::kPadAccent.withAlpha (0.09f));
                g.fillRect (xStart, inner.getY(), juce::jmax (1.0f, xEnd - xStart), inner.getHeight());

                // Crossfade overlap highlight at end of loop
                const float xfW = juce::jmax (2.0f, xf * inner.getWidth());
                g.setColour (Palette::kLiveAccent.withAlpha (0.20f));
                g.fillRect (juce::jmax (xStart, xEnd - xfW), inner.getY(), xfW, inner.getHeight());

                // Waveform mirror bars
                constexpr int n = aurora::dsp::WaveformSnapshot::kNumBins;
                const float step = inner.getWidth() / static_cast<float> (n);
                const float midY = inner.getCentreY();
                const float maxH = inner.getHeight() * 0.46f;

                g.setColour (Palette::kPadAccent.withAlpha (0.85f));
                for (int i = 0; i < n; ++i)
                {
                    const float pk = juce::jlimit (0.0f, 1.0f, snapshot->peaks[static_cast<size_t> (i)].load (std::memory_order_relaxed));
                    const float h = juce::jmax (1.0f, pk * maxH);
                    g.fillRect (inner.getX() + i * step, midY - h, juce::jmax (1.0f, step - 0.3f), h * 2.0f);
                }

                // Loop markers
                g.setColour (Palette::kLampGreen.withAlpha (0.8f));
                g.drawVerticalLine (static_cast<int> (xStart), inner.getY(), inner.getBottom());
                g.drawVerticalLine (static_cast<int> (xEnd), inner.getY(), inner.getBottom());

                // Moving playhead
                const float phX = inner.getX() + ph * inner.getWidth();
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.fillRect (phX - 1.0f, inner.getY(), 2.0f, inner.getHeight());

                g.setColour (Palette::kTextPrimary.withAlpha (0.85f));
                g.setFont (juce::Font (juce::FontOptions (10.0f).withStyle ("Bold")));
                g.drawText ("LOOP  |  LAYERS: " + juce::String (layers) + "/4",
                            inner.withHeight (14.0f), juce::Justification::topRight);
            }
        }

        // Flashing "NO SIGNAL" indicator
        if (noSignalAlpha > 0.02f)
        {
            g.setColour (Palette::kDangerRed.withAlpha (0.88f * noSignalAlpha));
            auto badge = b.withSizeKeepingCentre (190.0f, 30.0f);
            g.fillRoundedRectangle (badge, 6.0f);
            g.setColour (juce::Colours::white.withAlpha (noSignalAlpha));
            g.setFont (juce::Font (juce::FontOptions (12.0f).withStyle ("Bold")));
            g.drawText ("NO SIGNAL (< -55 dBFS)", badge, juce::Justification::centred);
        }
    }

private:
    const aurora::dsp::WaveformSnapshot* snapshot = nullptr;
    float noSignalAlpha = 0.0f;
    float animPhase = 0.0f;
};

} // namespace aurora::ui
