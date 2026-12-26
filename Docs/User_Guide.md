# Aurora Sustain — User Guide

## Overview
**Aurora Sustain** is a zero-live-latency guitar sustain and echo plugin built with JUCE 9 and C++20. It lets you capture a chord with a footswitch, keep it ringing cleanly, and solo over it immediately.

## Engines
| Engine | Description |
|---|---|
| **Classic SOS** | Faithful long-delay Sound-on-Sound loop (500–4000 ms, default 1500 ms). Uses exact T60 decay (`2–120 s` or `Infinite`), post-loop all-pass `Smear`, `-3 dBFS` internal soft saturation, auto-swell on Capture, and manual expression pedal swell (`CC 11`). |
| **Hold Loop** | Natural-tone seamless chord looper with lock-free worker-thread normalized cross-correlation loop search (`±50 ms`), correlation-compensated crossfade, and 4-point Hermite interpolation. |
| **Hold Smooth** | STFT spectral freeze (`8192` FFT at 44.1/48 kHz, `16384` at 88.2/96 kHz, 75% overlap, Hann window) with instantaneous-frequency phase advance, peak phase locking, organic `Movement`, subtle L/R decorrelation, and evenly spread per-sample IFFT computation. |

## Signal Flow
```
Input Trim -> DC Blocker (10 Hz) -> Soft Compressor -> 2x Min-Phase Warm Boost
   +-> LIVE ------------------------> Dry -------------------------+
   |    +-> Live Echo (370 ms) -----> Echo Repeats --------------+ |
   +-> Capture Ring (12 s) -> Hold Loop / Hold Smooth --+        | |
   +-> SOS Send (Expr/Auto) -> 1500 ms SOS Delay -------+-> PAD -+ |
                                        HPF / LPF / Tilt / Width | |
                                                                 v v
                                                     Mix Law -> Output -> Limiter (-0.3 dBFS)
```

Exact Mix Law:
- `dryGain = min(1, 2 * (1 - mix))`
- `wetGain = min(1, 2 * mix)`
- At `50%`, both dry and wet sit at unity gain.

## Factory Presets
1. `Classic SOS 1500`
2. `Warm Infinite Hold`
3. `Smooth Pad`
4. `Momentary Swell`
5. `Echo Lead 370`

## Default MIDI Mapping
| Function | Default | Notes |
|---|---|---|
| Capture / Replace | CC 80 | `>= 64` pressed |
| Release | CC 81 | Hold 2 s = Panic (50 ms fade + clear) |
| Layer On/Off | CC 82 | Up to 4 layers with gain compensation |
| Engine Cycle | CC 83 | Cycles Classic SOS / Hold Loop / Hold Smooth |
| Echo On/Off | CC 84 | Soft bypass lets repeats ring out |
| Tap Tempo | CC 85 | Sets Echo Time (50–2000 ms) |
| Undo Last Layer | CC 86 | Fades out newest layer |
| SOS Send | CC 11 | Expression pedal (higher of pedal & knob wins) |
| Pad Level | Unassigned | Optional 2nd expression pedal |

Open **ADV** in the plugin header to remap any function via **MIDI Learn**, toggle **One-Switch Mode** (short tap = Capture on release using press timestamp; hold 800 ms = Release), adjust **Attack Skip**, choose **Latch/Momentary**, enable **Echo on Pad**, **Host Tempo Sync**, set **MIDI Channel**, or save global defaults.

## Safety
- Zero-latency output peak limiter / soft clipper at `-0.3 dBFS`.
- `ScopedNoDenormals` and NaN/Inf detection with automatic buffer recovery.
- All gain changes ramped (`>= 10 ms`).
- Panic button clears every buffer safely after a 50 ms fade.
