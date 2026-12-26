#pragma once

#include <atomic>
#include <cstdint>

namespace aurora::control
{

enum class SustainState : int
{
    Idle = 0,
    Capturing,
    Holding,
    Replacing,
    Layering,
    Releasing
};

// Deterministic state machine for Capture / Replace / Layer / Release / Panic transitions.
// Handles every press in every state, including Capture during Releasing and multiple events per block.
class StateMachine
{
public:
    enum class Event
    {
        CapturePress,
        CaptureRelease,
        CaptureCompleted,
        TransitionFinished,
        ReleasePress,
        ReleaseFinished,
        Panic
    };

    void reset() noexcept
    {
        state = SustainState::Idle;
        publishedState.store (static_cast<int> (state), std::memory_order_relaxed);
    }

    SustainState getState() const noexcept { return state; }
    SustainState getPublishedState() const noexcept
    {
        return static_cast<SustainState> (publishedState.load (std::memory_order_relaxed));
    }

    void handleEvent (Event ev, bool layerMode, bool isMomentary) noexcept
    {
        switch (ev)
        {
            case Event::Panic:
                state = SustainState::Releasing;
                break;

            case Event::CapturePress:
                switch (state)
                {
                    case SustainState::Idle:
                    case SustainState::Releasing:
                        state = SustainState::Capturing;
                        break;
                    case SustainState::Capturing:
                        // Restart capture cleanly
                        state = SustainState::Capturing;
                        break;
                    case SustainState::Holding:
                    case SustainState::Replacing:
                    case SustainState::Layering:
                        state = layerMode ? SustainState::Layering : SustainState::Replacing;
                        break;
                }
                break;

            case Event::CaptureRelease:
                if (isMomentary)
                {
                    if (state == SustainState::Capturing
                        || state == SustainState::Holding
                        || state == SustainState::Replacing
                        || state == SustainState::Layering)
                    {
                        state = SustainState::Releasing;
                    }
                }
                break;

            case Event::CaptureCompleted:
                if (state == SustainState::Capturing)
                    state = SustainState::Holding;
                else if (state == SustainState::Replacing || state == SustainState::Layering)
                    state = SustainState::Holding;
                break;

            case Event::TransitionFinished:
                if (state == SustainState::Replacing || state == SustainState::Layering)
                    state = SustainState::Holding;
                break;

            case Event::ReleasePress:
                if (state != SustainState::Idle)
                    state = SustainState::Releasing;
                break;

            case Event::ReleaseFinished:
                if (state == SustainState::Releasing)
                    state = SustainState::Idle;
                break;
        }

        publishedState.store (static_cast<int> (state), std::memory_order_relaxed);
    }

private:
    SustainState state = SustainState::Idle;
    std::atomic<int> publishedState { 0 };
};

} // namespace aurora::control
