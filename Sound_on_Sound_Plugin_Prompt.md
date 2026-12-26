# Programming Prompt: "Sound on Sound" Chord Sustain + Echo Guitar Plugin

> Working title: **Aurora Sustain**. Give this whole file to your coding assistant or developer.

---

## 1. Your role and mission

You are a senior audio DSP engineer and JUCE/C++ plugin developer. Build a production-quality guitar effect that lets a player:

1. Strum a chord.
2. Hit a **MIDI footswitch**.
3. Hear that chord sustain, with echo, for as long as wanted.
4. Play melodies and solos over it, with zero added latency on the live signal.
5. Change, layer or release the chord from the floor, without touching the computer.

Write complete, compiling code. No pseudo-code, stubs or `TODO` placeholders in delivered milestones. If a requirement is ambiguous or technically unsound, say so and propose a fix before coding around it.

---

## 2. Musical reference

**Target feel:** the sustained-chord technique David Gilmour used on *Shine On You Crazy Diamond* on the 2006 On an Island tour (*Remember That Night*, Royal Albert Hall, May 2006).

**How the original worked** (per the fan research site [Gilmourish](https://www.gilmourish.com/?p=287); treat as a well-informed reference, not a manufacturer spec):

- It was **not a single freeze pedal or looper**. The guitar signal was split, with a Pete Cornish A/B router feeding a **Roland digital delay set to 1500 ms**, ringing for about 20 seconds.
- A **volume pedal** swelled each chord into that delay channel.
- The delay channel had its **own Hiwatt amp and WEM cabinet**.
- The pedal was then pulled back and the solo played through the normal signal path while the pad kept ringing.
- The live tone was simple: red Stratocaster, compressor (Demeter Compulator), Tube Driver, digital delay.
- The live echo for this song at the Albert Hall is listed as about **370 ms** ([Gilmourish settings](https://www.gilmourish.com/?page_id=220)).

So the plugin has two ways to sustain:

| Engine | Purpose |
|---|---|
| **Classic SOS** | Faithful recreation: long delay, pedal swells, natural decay of about 20 s |
| **Hold** | Modern extension: capture a chord and keep it indefinitely |

**Rules:** Do not sample, extract or ship any audio from the recording or album. Do not use artist, band, song or gear-maker names or logos in the product name, UI or presets. Numeric defaults here are starting points to be tuned by ear.

---

## 3. Signal flow

```
Guitar In (mono or stereo)
   |
Input Trim -> Compressor -> Warm Boost
   |
   +--> LIVE ----------------------------------> Dry ---------------------+
   |       +--> Echo (370 ms) -----------------> Echo repeats ----------+ |
   |                                                                    | |
   +--> Capture Ring Buffer -> HOLD engine (Loop | Smooth) --+          | |
   |                                                         +-> PAD BUS| |
   +--> SOS Send (expression pedal) -> 1500 ms SOS delay ----+     |    | |
                                                   Pad HPF/LPF/Tone/Width |
                                                                   |    | |
                                                                   v    v v
                                                            Mixer -> Output Gain
                                                                  -> Safety Limiter -> Out
Optional second output bus: PAD BUS only (to feed a separate amp).
```

**Mix law (use exactly this):**

```
dryGain = min(1, 2 * (1 - mix))     // mix in 0..1
wetGain = min(1, 2 * mix)
out = dryGain * liveLevel * live
    + wetGain * (echoRepeats + padLevel * pad)
```

At the default `mix = 0.5`, both dry and wet are at unity.

The capture and SOS inputs are tapped **from the guitar input chain only, never from the plugin output**. This rules out an internal feedback path between pad and capture.

---

## 4. DSP specification

### 4.1 Input conditioning
- Compressor: gentle, smooth, soft knee, one `Amount` control with auto make-up. Bypassable.
- Warm Boost: mild soft saturation, off by default, 2x oversampling with **minimum-phase IIR** filters. Fully bypassed at 0%.
- DC blocker (about 10 Hz).

### 4.2 Capture ring buffer
- Always recording the last 12 s, preallocated.
- On a Capture press, take audio **from the recent past**, so the chord just strummed is what gets held.
- Run onset detection. Start the captured window at least `Attack Skip` (150 ms) after the last onset, so the pick attack does not repeat.
- If less than `Capture Length` exists after that point, keep recording until the length is reached. If a new onset arrives first, stop there (minimum 250 ms).
- If there is no usable signal (below about -55 dBFS), ignore the press and flash a "no signal" indicator. Never replace a good pad with silence.

### 4.3 HOLD engine A: "Loop" (natural tone)
- Choose loop points by **normalized cross-correlation** between the tail and head regions (search about ±50 ms), to reduce phase cancellation and beating.
- Crossfade length adjustable 10 to 1000 ms, limited to 40% of the loop length.
- Use a **correlation-compensated crossfade**. With `a = 1 - t`, `b = t`, and `r` = correlation of the two segments clamped to 0..1:

```
out = (a * tail + b * head) / sqrt(a*a + b*b + 2*a*b*r)
```

This becomes equal-gain when `r = 1` and equal-power when `r = 0`.
- Fractional read positions use 4-point Hermite interpolation or better.
- Run the loop-point search on a worker thread and hand the result to the audio thread lock-free. The swell-in time covers the delay; if the search is late, start with default points and crossfade to the better ones.

### 4.4 HOLD engine B: "Smooth" (no audible repetition)
- STFT spectral freeze: Hann window, FFT 8192 at 44.1/48 kHz and 16384 at 88.2/96 kHz, 75% overlap or more.
- Average bin magnitudes over the captured frames. Advance each bin's phase by its measured instantaneous frequency, with phase locking around spectral peaks.
- A `Movement` control adds slow, small magnitude and phase variation so the pad does not sound like a static organ.
- Decorrelate left and right subtly and check mono compatibility.
- FFT work must be spread evenly across blocks, with no CPU spikes at small buffer sizes. Wet-path latency is acceptable; the dry path stays at zero.

Choose the factory default engine by listening tests. Start with Loop.

### 4.5 Classic SOS engine
- Stereo delay line, time 500 to 4000 ms, default **1500 ms**.
- Feedback gain is derived from the decay time `T60`:

```
g = 10 ^ (-3 * delaySeconds / T60Seconds)
// delay 1.5 s, T60 20 s  ->  g ≈ 0.60
```

- `T60` range 2 to 120 s plus **Infinite** (`g = 1`). Default 20 s.
- **SOS Send** is the virtual volume pedal: it controls only what enters the delay. At 0 the existing pad keeps ringing.
- New swells layer on top of what is already ringing.
- Footswitch behavior in this engine: **Capture** runs an auto-swell (ramps the send up over `Swell In`, holds it for one delay period, then ramps it down), so press it and then strum. **Release** fades the line out over `Release Time` and clears it. The expression pedal remains available for manual swells; the higher of the two send values wins.
- In the loop: transparent soft saturation that acts only above -3 dBFS. Tone filters and `Smear` (all-pass diffusion, to soften the 1.5 s pulse) sit **after** the delay output, outside the loop, so the stored audio does not degrade on each pass.
- Changing delay time crossfades between two read heads (no pitch glide). A `Clear` action fades the line out, then zeroes it without stalling the audio thread.

### 4.6 Live echo
- Separate from the SOS delay. Default time 370 ms, feedback 35% (about 3 to 4 audible repeats), repeat level 25%.
- High-pass 120 Hz and low-pass 4.5 kHz inside the echo loop.
- Tap tempo from the footswitch. Optional host tempo sync, off by default.
- Option "Echo on Pad" (off by default).
- Turning the echo off lets existing repeats ring out.

### 4.7 Hold behaviors
- **Latch:** press to capture and hold; Release fades out.
- **Momentary:** held only while the switch is down.
- **Replace** (default when a pad is already playing): the new chord crossfades in over `Chord Change` time; the old one fades out. No gap and no level bump.
- **Layer:** when enabled, a new capture adds to the pad. Up to 4 layers, with gain compensation and `Undo Last Layer`.

### 4.8 State machine
`IDLE -> CAPTURING -> HOLDING -> (REPLACING | LAYERING) -> HOLDING -> RELEASING -> IDLE`

Define behavior for every press in every state, including a Capture during RELEASING, and two presses within one audio block. No combination may click, lock up or leave a hidden buffer playing.

### 4.9 Safety
- All gain changes are ramped (at least 10 ms).
- Zero-latency peak limiter / soft clipper on the output, ceiling -0.3 dBFS.
- NaN/Inf detection that safely resets the affected buffer.
- `ScopedNoDenormals` in the audio callback.
- `Panic`: fast fade (50 ms), then clear every buffer.

---

## 5. MIDI footswitch and expression pedal

### Default mapping (all remappable)

| Function | Message | Notes |
|---|---|---|
| Capture / Replace | CC 80 | Value 64 or higher = pressed |
| Release | CC 81 | Hold 2 s = Panic |
| Layer on/off | CC 82 | |
| Engine / mode cycle | CC 83 | |
| Echo on/off | CC 84 | |
| Tap tempo | CC 85 | |
| Undo last layer | CC 86 | |
| **SOS Send (volume-pedal swell)** | **CC 11** (expression) | Smoothed, with adjustable taper and calibration |
| Pad Level | unassigned | For a second expression pedal |

### Requirements
- **MIDI Learn** for every control (right-click, Learn, press pedal). CC and Note messages are both supported.
- Channel: Omni by default, selectable.
- Pedal type per switch: **Momentary** (127 on press, 0 on release) or **Latching** (one message per press). Auto-detect during Learn when possible. Momentary behavior and long-press gestures require a momentary switch.
- **One-switch mode:** short tap = capture/replace (fires on switch release, using the press timestamp); hold 800 ms = release. Firing on release stops a long press from capturing first.
- **Sample-accurate** handling: split the audio block at MIDI event positions.
- Debounce repeated messages (about 30 ms).
- Do not depend on Program Change; VST3 hosts do not deliver it consistently.
- Capture, Release, Layer and Panic are also exposed as automatable parameters. Trigger on edges only, so automation and MIDI cannot double-fire.
- Save mappings in the plugin state, and allow saving a global default mapping.
- Show a MIDI activity light and the last received message.

---

## 6. Parameters

All parameters use `AudioProcessorValueTreeState`, have stable versioned IDs, and support automation.

| ID | Name | Range | Default |
|---|---|---|---|
| `input_trim` | Input Trim | -24 to +24 dB | 0 |
| `comp_amount` | Compressor | 0 to 100% | 30 |
| `boost_amount` | Warm Boost | 0 to 100% | 0 |
| `engine` | Engine | Classic SOS / Hold Loop / Hold Smooth | Hold Loop |
| `hold_behavior` | Hold Behavior | Latch / Momentary | Latch |
| `layer_on` | Layer | off / on | off |
| `capture_length` | Capture Length | 250 to 8000 ms | 2000 |
| `attack_skip` | Attack Skip | 0 to 500 ms | 150 |
| `loop_xfade` | Loop Crossfade | 10 to 1000 ms | 250 |
| `swell_in` | Swell In | 10 to 5000 ms | 600 |
| `change_time` | Chord Change | 20 to 5000 ms | 500 |
| `release_time` | Release Time | 20 ms to 15 s | 3 s |
| `hold_decay` | Sustain | 2 to 120 s, Infinite | Infinite |
| `movement` | Movement (Smooth) | 0 to 100% | 25 |
| `sos_time` | SOS Delay Time | 500 to 4000 ms | 1500 |
| `sos_decay` | SOS Decay | 2 to 120 s, Infinite | 20 s |
| `sos_send` | SOS Send | 0 to 100% | 0 |
| `smear` | Smear | 0 to 100% | 20 |
| `echo_on` | Echo | off / on | on |
| `echo_time` | Echo Time | 50 to 2000 ms | 370 |
| `echo_feedback` | Echo Feedback | 0 to 90% | 35 |
| `echo_level` | Echo Level | 0 to 100% | 25 |
| `echo_tone` | Echo Tone (LPF) | 1 to 12 kHz | 4.5 kHz |
| `pad_tone` | Pad Tone (tilt) | -100 to +100 | 0 |
| `pad_hpf` | Pad High-Pass | 20 to 1000 Hz | 90 |
| `pad_lpf` | Pad Low-Pass | 1 to 20 kHz | 8 kHz |
| `pad_width` | Stereo Width | 0 to 200% | 100 |
| `live_level` | Live Level | -inf to +6 dB | 0 |
| `pad_level` | Sustained Level | -inf to +6 dB | -6 |
| `mix` | Dry/Wet | 0 to 100% | 50 |
| `output_gain` | Output | -24 to +12 dB | 0 |

Factory presets: `Classic SOS 1500`, `Warm Infinite Hold`, `Smooth Pad`, `Momentary Swell`, `Echo Lead 370`.

---

## 7. User interface

- Style: premium vintage rack / studio hardware. Original artwork only.
- Two clearly separated, differently colored sections: **LIVE SIGNAL** and **SUSTAINED SIGNAL**.
- Large illuminated **CAPTURE** button and a **RELEASE** button.
- Lamp states: off (empty), blinking (capturing), solid (holding), fading (releasing).
- Waveform display with loop points, crossfade region and playhead; in SOS mode, show the delay cycle and remaining decay.
- Large tactile rotary knobs with value readouts, fine adjust with Shift, double-click to reset.
- Secondary settings in an "Advanced" drawer.
- MIDI Learn overlay, activity LED, preset bar.
- Readable on a dim stage; resizable from 75% to 200%; HiDPI.
- The UI reads audio data only through lock-free FIFOs and atomics.

---

## 8. Technical requirements

### Framework and formats
- **JUCE 9.0.7 or newer** (pinned tag), **C++20**, **CMake**.
- Formats: **VST3** (Windows, macOS), **AU** (macOS), **Standalone** (for live pedal use).
- macOS universal binary (arm64 + x86_64).
- Licensing: JUCE is AGPLv3 or commercial, so check which applies before distribution. The VST3 SDK is MIT since version 3.8; the VST name and logo still follow Steinberg's trademark rules.

### MIDI configuration (important)
```cmake
juce_add_plugin(AuroraSustain
    FORMATS                VST3 AU Standalone
    IS_SYNTH               FALSE
    NEEDS_MIDI_INPUT       TRUE
    AU_MAIN_TYPE           kAudioUnitType_MusicEffect
    # plus company, codes, product name, etc.
)
```
An AU effect must be a **Music Effect (`aumf`)** to receive MIDI. Verify VST3 CC reception in real hosts, not only in the Standalone app.

### Audio
- Sample rates 44.1, 48, 88.2, 96 kHz (and no failure at 176.4/192).
- Buffer sizes 1 to 4096 samples, including sizes that vary between calls.
- Mono to mono, mono to stereo, stereo to stereo.
- Implement both `float` and `double` processing (`supportsDoublePrecisionProcessing`); keep recursive state in double. AU hosts will normally run 32-bit float.
- **0 samples of latency** on the live path.
- Report an infinite or very long tail, so hosts do not suspend the plugin while the pad plays with silent input.
- Transport stop/start must not erase a held pad.
- On sample-rate change, safely clear buffers and tell the user.
- Soft bypass lets echo and pad tails ring out.

### Real-time safety
- No allocation, locks, file access, logging or system calls on the audio thread.
- All buffers preallocated in `prepareToPlay`.
- Communication through atomics and single-producer/single-consumer FIFOs.
- Target: under 5% of one modern CPU core at 48 kHz / 128 samples, with no spikes.

---

## 9. Project structure

```
CMakeLists.txt
Source/
  PluginProcessor.{h,cpp}
  PluginEditor.{h,cpp}
  Parameters.{h,cpp}
  dsp/   RingBuffer, OnsetDetector, LoopEngine, SpectralHold,
         SosDelay, Echo, Compressor, Boost, Filters, Limiter
  control/ StateMachine, MidiMapper, FootswitchGestures
  ui/    LookAndFeel, Knob, CaptureButton, WaveformView, MidiLearnOverlay
Tests/   Catch2 unit tests + offline render harness
Docs/    User guide + host setup guide
```

---

## 10. Milestones

Deliver each as a buildable project, with a short test report and listening instructions. Wait for feedback after M1 and M2.

1. **M1:** Hold Loop engine, live path, state machine, MIDI CC control, generic UI, Standalone + VST3.
2. **M2:** Classic SOS engine, expression-pedal swell, live echo, tap tempo.
3. **M3:** Smooth spectral hold, layering, undo, compressor, boost, safety stage.
4. **M4:** Custom UI, MIDI Learn, presets, AU.
5. **M5:** Optimization, full test suite, documentation, installers, code signing and notarization.

---

## 11. Testing and acceptance

### Automated tests
- No clicks on capture, release, replace, layer or bypass (check sample-to-sample jumps with a sine input).
- Infinite Hold: level drifts less than 0.5 dB over 10 minutes.
- SOS: measured T60 within 5% of the set value.
- Echo time accurate to within 1 ms.
- No NaN/Inf or clipping above the ceiling under random parameter and MIDI fuzzing.
- No allocation in `processBlock` (instrumented allocator).
- All sample rates and buffer sizes.
- `pluginval` at strictness level 10; `auval -v aumf <subtype> <manufacturer>`.

### Player acceptance test
1. Strum G minor, press CAPTURE: the chord swells in with no pick attack and no click.
2. Mute the strings: the chord keeps sounding.
3. Solo over it: the pad does not change, and the live guitar feels immediate.
4. Strum D minor, press CAPTURE: smooth chord change. Repeat with C minor.
5. Press RELEASE: a 3-second fade.
6. In Classic SOS mode, swell a chord with the expression pedal, pull the pedal back and solo while the pad decays over about 20 s.
7. Do all of this using only the feet.

### Listening test
Compare by ear against an official release of the 2006 performance for pad smoothness, echo timing and balance between pad and lead. The amp, cabinet, guitar and reverb also shape that sound, so expect the plugin alone not to match it exactly.

---

## 12. Host setup guide (include in Docs/)

- **Standalone:** choose audio interface (ASIO on Windows where available) and MIDI device. Simplest route for live use.
- **Reaper:** set the guitar track's input and also route the pedal's MIDI to that track or plugin.
- **Ableton Live:** add a MIDI track from the pedal and set "MIDI To" to the audio track, then to the plugin.
- **Logic Pro:** load as a MIDI-controlled effect on a software instrument track with the guitar as side-chain input, or map automatable parameters with Controller Assignments. Test and document both, including the latency of each.
- **Cubase:** route a MIDI track to the plugin.

Verify every set of steps in the actual host version before publishing the guide.
