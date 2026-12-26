#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

namespace aurora::control
{

enum class MidiFunction : int
{
    Capture = 0,
    Release,
    LayerToggle,
    EngineCycle,
    EchoToggle,
    TapTempo,
    UndoLayer,
    SosSend,
    PadLevel,
    Count
};

enum class BindingKind : int
{
    Unassigned = 0,
    CC,
    Note
};

enum class PedalType : int
{
    Momentary = 0,
    Latching
};

struct MidiBinding
{
    BindingKind kind = BindingKind::Unassigned;
    int number = 0;         // CC# (0..127) or Note# (0..127)
    int channel = 0;        // 0 = Omni, 1..16 = specific channel
    PedalType pedalType = PedalType::Momentary;
    float expMin = 0.0f;    // Calibration min (0..1)
    float expMax = 1.0f;    // Calibration max (0..1)
    float expCurve = 1.0f;  // Taper exponent (0.4 = log-ish, 1.0 = linear, 2.2 = exp)

    bool isAssigned() const noexcept { return kind != BindingKind::Unassigned; }

    bool matches (const juce::MidiMessage& msg, int globalChannel) const noexcept
    {
        if (! isAssigned())
            return false;

        const int chFilter = (channel > 0) ? channel : globalChannel;
        if (chFilter > 0 && msg.getChannel() != chFilter)
            return false;

        if (kind == BindingKind::CC && msg.isController())
            return msg.getControllerNumber() == number;

        if (kind == BindingKind::Note && (msg.isNoteOn() || msg.isNoteOff()))
            return msg.getNoteNumber() == number;

        return false;
    }

    float mapContinuous (int value0to127) const noexcept
    {
        const float raw = std::clamp (static_cast<float> (value0to127) / 127.0f, 0.0f, 1.0f);
        const float span = std::max (0.01f, expMax - expMin);
        const float calibrated = std::clamp ((raw - expMin) / span, 0.0f, 1.0f);
        return std::pow (calibrated, std::clamp (expCurve, 0.25f, 4.0f));
    }
};

// Thread-safe remappable MIDI CC/Note table with Learn mode & auto-detect Momentary/Latching.
// Default mapping strictly matches Section 5 of the spec.
class MidiMapper
{
public:
    static constexpr int kNumFunctions = static_cast<int> (MidiFunction::Count);

    MidiMapper()
    {
        loadFactoryDefaults();
    }

    void loadFactoryDefaults() noexcept
    {
        bindings.fill (MidiBinding {});
        setBinding (MidiFunction::Capture,     { BindingKind::CC, 80, 0, PedalType::Momentary });
        setBinding (MidiFunction::Release,     { BindingKind::CC, 81, 0, PedalType::Momentary });
        setBinding (MidiFunction::LayerToggle, { BindingKind::CC, 82, 0, PedalType::Latching  });
        setBinding (MidiFunction::EngineCycle, { BindingKind::CC, 83, 0, PedalType::Latching  });
        setBinding (MidiFunction::EchoToggle,  { BindingKind::CC, 84, 0, PedalType::Latching  });
        setBinding (MidiFunction::TapTempo,    { BindingKind::CC, 85, 0, PedalType::Momentary });
        setBinding (MidiFunction::UndoLayer,   { BindingKind::CC, 86, 0, PedalType::Momentary });
        setBinding (MidiFunction::SosSend,     { BindingKind::CC, 11, 0, PedalType::Momentary, 0.0f, 1.0f, 1.0f });
        setBinding (MidiFunction::PadLevel,    { BindingKind::Unassigned, 0, 0, PedalType::Momentary, 0.0f, 1.0f, 1.0f });
        globalChannel.store (0, std::memory_order_relaxed);
    }

    void setBinding (MidiFunction fn, const MidiBinding& b) noexcept
    {
        const auto idx = static_cast<size_t> (fn);
        if (idx >= bindings.size())
            return;
        bindings[idx] = b;
    }

    MidiBinding getBinding (MidiFunction fn) const noexcept
    {
        const auto idx = static_cast<size_t> (fn);
        if (idx >= bindings.size())
            return {};
        return bindings[idx];
    }

    void setGlobalChannel (int ch0Omni) noexcept
    {
        globalChannel.store (std::clamp (ch0Omni, 0, 16), std::memory_order_relaxed);
    }

    int getGlobalChannel() const noexcept
    {
        return globalChannel.load (std::memory_order_relaxed);
    }

    // MIDI Learn API (UI calls startLearn / cancelLearn)
    void startLearn (MidiFunction fn) noexcept
    {
        learnActive.store (true, std::memory_order_release);
        learnTarget.store (static_cast<int> (fn), std::memory_order_release);
        learnWaitingRelease = false;
        learnCapturedValue = -1;
        learnCapturedMs = 0;
    }

    void cancelLearn() noexcept
    {
        learnActive.store (false, std::memory_order_release);
        learnTarget.store (-1, std::memory_order_release);
        learnWaitingRelease = false;
    }

    bool isLearning() const noexcept { return learnActive.load (std::memory_order_acquire); }
    int getLearnTarget() const noexcept { return learnTarget.load (std::memory_order_acquire); }

    // Called on audio thread when a MIDI message arrives.
    // Returns true if the message was consumed by MIDI Learn.
    bool processLearnIfActive (const juce::MidiMessage& msg, int64_t nowMs) noexcept
    {
        if (! learnActive.load (std::memory_order_acquire))
            return false;

        const bool isCC = msg.isController();
        const bool isNote = msg.isNoteOn() || msg.isNoteOff();
        if (! isCC && ! isNote)
            return false;

        const int targetIdx = learnTarget.load (std::memory_order_acquire);
        if (targetIdx < 0 || targetIdx >= kNumFunctions)
        {
            cancelLearn();
            return false;
        }

        const auto fn = static_cast<MidiFunction> (targetIdx);
        const int num = isCC ? msg.getControllerNumber() : msg.getNoteNumber();
        const int val = isCC ? msg.getControllerValue() : (msg.isNoteOn() ? msg.getVelocity() : 0);
        const auto kind = isCC ? BindingKind::CC : BindingKind::Note;

        // If waiting for release to auto-detect momentary vs latching
        if (learnWaitingRelease)
        {
            if (kind == learnCapturedKind && num == learnCapturedNum && val < 64 && nowMs - learnCapturedMs < 1500)
            {
                auto b = bindings[static_cast<size_t> (fn)];
                b.pedalType = PedalType::Momentary;
                bindings[static_cast<size_t> (fn)] = b;
                cancelLearn();
                learnCompletedFlag.store (true, std::memory_order_release);
                return true;
            }
            if (nowMs - learnCapturedMs >= 1500)
            {
                // No release message arrived -> Latching pedal
                cancelLearn();
                learnCompletedFlag.store (true, std::memory_order_release);
            }
            return false;
        }

        // First press binds immediately
        MidiBinding b = bindings[static_cast<size_t> (fn)];
        b.kind = kind;
        b.number = num;
        b.channel = 0; // Respect global channel unless user narrows later
        b.pedalType = (fn == MidiFunction::SosSend || fn == MidiFunction::PadLevel)
                          ? PedalType::Momentary
                          : PedalType::Latching;
        bindings[static_cast<size_t> (fn)] = b;

        if (fn == MidiFunction::SosSend || fn == MidiFunction::PadLevel)
        {
            cancelLearn();
            learnCompletedFlag.store (true, std::memory_order_release);
            return true;
        }

        // Wait briefly for a release message to auto-detect Momentary switch
        learnWaitingRelease = true;
        learnCapturedKind = kind;
        learnCapturedNum = num;
        learnCapturedValue = val;
        learnCapturedMs = nowMs;
        return true;
    }

    bool consumeLearnCompleted() noexcept
    {
        return learnCompletedFlag.exchange (false, std::memory_order_acquire);
    }

    // Telemetry for UI activity LED & last message readout
    void recordActivity (const juce::MidiMessage& msg) noexcept
    {
        lastActivityType.store (msg.isController() ? 1 : (msg.isNoteOn() ? 2 : (msg.isNoteOff() ? 3 : 0)),
                                std::memory_order_relaxed);
        lastActivityNum.store (msg.isController() ? msg.getControllerNumber()
                                                  : ((msg.isNoteOn() || msg.isNoteOff()) ? msg.getNoteNumber() : 0),
                               std::memory_order_relaxed);
        lastActivityVal.store (msg.isController() ? msg.getControllerValue()
                                                  : (msg.isNoteOn() ? msg.getVelocity() : 0),
                               std::memory_order_relaxed);
        lastActivityCh.store (msg.getChannel(), std::memory_order_relaxed);
        activityCounter.fetch_add (1, std::memory_order_release);
    }

    struct ActivityInfo
    {
        int type = 0; // 1=CC, 2=NoteOn, 3=NoteOff
        int num = 0;
        int val = 0;
        int ch = 0;
        uint32_t counter = 0;
    };

    ActivityInfo getLastActivity() const noexcept
    {
        ActivityInfo info;
        info.counter = activityCounter.load (std::memory_order_acquire);
        info.type = lastActivityType.load (std::memory_order_relaxed);
        info.num = lastActivityNum.load (std::memory_order_relaxed);
        info.val = lastActivityVal.load (std::memory_order_relaxed);
        info.ch = lastActivityCh.load (std::memory_order_relaxed);
        return info;
    }

    static juce::String getFunctionName (MidiFunction fn)
    {
        switch (fn)
        {
            case MidiFunction::Capture:     return "Capture / Replace";
            case MidiFunction::Release:     return "Release (Hold 2s = Panic)";
            case MidiFunction::LayerToggle: return "Layer On/Off";
            case MidiFunction::EngineCycle: return "Engine Cycle";
            case MidiFunction::EchoToggle:  return "Echo On/Off";
            case MidiFunction::TapTempo:    return "Tap Tempo";
            case MidiFunction::UndoLayer:   return "Undo Last Layer";
            case MidiFunction::SosSend:     return "SOS Send (Expr)";
            case MidiFunction::PadLevel:    return "Pad Level (Expr)";
            case MidiFunction::Count:       break;
        }
        return {};
    }

    static juce::String describeBinding (const MidiBinding& b)
    {
        if (! b.isAssigned())
            return "Unassigned";
        const juce::String prefix = (b.kind == BindingKind::CC) ? "CC " : "Note ";
        const juce::String typeStr = (b.pedalType == PedalType::Momentary) ? " (Mom)" : " (Lat)";
        return prefix + juce::String (b.number) + typeStr;
    }

    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto root = std::make_unique<juce::XmlElement> ("AuroraMidiMap");
        root->setAttribute ("globalChannel", globalChannel.load (std::memory_order_relaxed));
        for (int i = 0; i < kNumFunctions; ++i)
        {
            const auto& b = bindings[static_cast<size_t> (i)];
            auto* el = root->createNewChildElement ("Binding");
            el->setAttribute ("fn", i);
            el->setAttribute ("kind", static_cast<int> (b.kind));
            el->setAttribute ("number", b.number);
            el->setAttribute ("channel", b.channel);
            el->setAttribute ("pedalType", static_cast<int> (b.pedalType));
            el->setAttribute ("expMin", b.expMin);
            el->setAttribute ("expMax", b.expMax);
            el->setAttribute ("expCurve", b.expCurve);
        }
        return root;
    }

    void fromXml (const juce::XmlElement& root) noexcept
    {
        if (! root.hasTagName ("AuroraMidiMap"))
            return;
        globalChannel.store (std::clamp (root.getIntAttribute ("globalChannel", 0), 0, 16), std::memory_order_relaxed);
        for (auto* el : root.getChildIterator())
        {
            if (! el->hasTagName ("Binding"))
                continue;
            const int fn = el->getIntAttribute ("fn", -1);
            if (fn < 0 || fn >= kNumFunctions)
                continue;
            MidiBinding b;
            b.kind = static_cast<BindingKind> (std::clamp (el->getIntAttribute ("kind", 0), 0, 2));
            b.number = std::clamp (el->getIntAttribute ("number", 0), 0, 127);
            b.channel = std::clamp (el->getIntAttribute ("channel", 0), 0, 16);
            b.pedalType = static_cast<PedalType> (std::clamp (el->getIntAttribute ("pedalType", 0), 0, 1));
            b.expMin = static_cast<float> (std::clamp (el->getDoubleAttribute ("expMin", 0.0), 0.0, 0.99));
            b.expMax = static_cast<float> (std::clamp (el->getDoubleAttribute ("expMax", 1.0), 0.01, 1.0));
            b.expCurve = static_cast<float> (std::clamp (el->getDoubleAttribute ("expCurve", 1.0), 0.25, 4.0));
            bindings[static_cast<size_t> (fn)] = b;
        }
    }

    // Save/load global default mapping file in user AppData directory
    static juce::File getGlobalMappingFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("AuroraAudio")
            .getChildFile ("AuroraSustain_MidiMap.xml");
    }

    bool saveGlobalDefault() const
    {
        const auto file = getGlobalMappingFile();
        file.getParentDirectory().createDirectory();
        if (auto xml = toXml())
            return xml->writeTo (file);
        return false;
    }

    bool loadGlobalDefault()
    {
        const auto file = getGlobalMappingFile();
        if (! file.existsAsFile())
            return false;
        if (auto xml = juce::XmlDocument::parse (file))
        {
            fromXml (*xml);
            return true;
        }
        return false;
    }

private:
    std::array<MidiBinding, kNumFunctions> bindings {};
    std::atomic<int> globalChannel { 0 };

    std::atomic<bool> learnActive { false };
    std::atomic<int> learnTarget { -1 };
    std::atomic<bool> learnCompletedFlag { false };
    bool learnWaitingRelease = false;
    BindingKind learnCapturedKind = BindingKind::CC;
    int learnCapturedNum = 0;
    int learnCapturedValue = -1;
    int64_t learnCapturedMs = 0;

    std::atomic<int> lastActivityType { 0 };
    std::atomic<int> lastActivityNum { 0 };
    std::atomic<int> lastActivityVal { 0 };
    std::atomic<int> lastActivityCh { 0 };
    std::atomic<uint32_t> activityCounter { 0 };
};

} // namespace aurora::control
