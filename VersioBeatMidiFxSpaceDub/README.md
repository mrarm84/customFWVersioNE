# VersioBeatMidiFxSpaceDub

**VersioBeatMidiFxSpace + a dub techno stab over USB MIDI.** The sound, knobs and jacks are exactly the same as VersioBeatMidiFxSpace. On top of that, the Versio counts the kicks (CV 6 triggers or incoming USB MIDI notes) in bars of 4. On the **first kick of every bar** it plays a short 2-note chord on a synth.

| What | Value (constants in `namespace stab`) |
|---|---|
| Chord | C3 + Eb3 (notes 48 + 51), a minor stab, velocity 100 |
| Channel | MIDI ch 2. The CC / gate / scope data stays on ch 1 |
| Length | 200 ms, then Note Off. The synth's delay or reverb makes the dub tail |
| Every | 4 kicks (kick tempo / 4), on the first one |
| Program Change | PC 0 (patch 1), sent once, on the very first kick after start-up or after the kicks stop for 2 s |

- Incoming notes on ch 2 are **not** used as kicks, so a host that echoes the stab back can't cause a feedback loop.
- **Hookup with an MPC:** Versio micro-USB → hub → MPC USB-A (the MPC is the USB host). MPC MIDI OUT (DIN) → synth. On the MPC, turn on the Versio as an input, make a MIDI track with output = the DIN out and the synth's channel, input = Versio, and Soft Thru = As Track.

Firmware: `build/VersioBeatMidiFxSpaceDub.bin` (bootloader build, flashed like the previous ones).

---

# VersioBeatMidiFxSpace (everything below is unchanged)

**A "space" FX bank for the Noise Engineering Versio:** 12 delays, reverse delays, choruses and reverbs. **K0 picks the engine.** It has no tape mangling, bender or resonator. Every engine is played with the same controls. K1 and K2 are the engine's two parameters, and every other knob, switch and jack does the same job in all 12. **CV 6 always plays a kick.** Everything ends in a little **drive** and a gentle **VCA compressor**.

```
IN ─┬─► ENGINE (K0) ─► FILTER A ─┐
    │                  (moves)   ├─► 50 % wet ─► FILTER B ─► + KICK ─► DRIVE ─► VCA ─► OUT
    └──────────── dry ───────────┘                (moves)
```

It grew out of VersioBeatMidiFxEngines2. The clock, filters, mod switches, kick, HOLD button, K0 settle and ring-out, LEDs and USB MIDI work the same way.

Firmware: `build/VersioBeatMidiFxSpace.bin` (bootloader build, flashed like the previous ones).

## Engines (K0, + CV 1)
| # | Engine | What it is | K1 FX A | K2 FX B | LED 0 |
|---|---|---|---|---|---|
| 1 | **DELAY** | clean stereo delay | time: beat ratios 1/4, 1/3, 1/2, 2/3, 3/4, 1, 1½, 2 | feedback | amber |
| 2 | **PING** | ping-pong (mono in, repeats bounce L → R) | time | feedback | yellow |
| 3 | **DUB** | delay with band-passed repeats (400 Hz–1.8 kHz): each one thinner and darker | time | feedback | red-orange |
| 4 | **CHO-ECHO** | delay with chorused, wide repeats | time | feedback | lime |
| 5 | **REVERSE** | reverse delay: each chunk is played backwards | chunk: 1/4 … 4 beats | feedback | magenta |
| 6 | **FLIP** | reverse ping-pong: every bounce flips direction (backwards, forwards, …) | chunk | feedback | pink |
| 7 | **CHORUS** | stereo 2-voice chorus | rate: 1/32 … 4 cycles per beat | depth | mint |
| 8 | **ENSEMBLE** | 3-voice ensemble chorus with a light vibrato (3 per beat) | rate | depth | cyan |
| 9 | **HALL** | StarLab dense hall + stereo chorus | decay | chorus depth | blue |
| 10 | **HPF VERB** | bright, diffuse reverb, high-passed before and after | decay | high-pass 150 Hz … 3 kHz | pale blue |
| 11 | **REV VERB** | the reverb tail played backwards in clocked chunks: swells | decay | chunk ½, 1, 1½, 2 beats | indigo |
| 12 | **SHIMMER** | StarLab diffuse + octave-up shimmer + chorus | decay | shimmer | violet |

- Delay times, reverse chunks and chorus rates all follow the clock. When a time is longer than 2 s at a slow tempo, it is halved until it fits.
- A new delay time **crossfades** over 30 ms, with no pitch glide. Slow tempo drift is followed smoothly.
- **HOLD** (button): the delays loop forever with no input, the chorus LFO stops, and the reverbs go infinite.
- The wet levels are matched to DELAY within 0.1 dB on the test loop. The exception is HPF VERB, which is 4.5 dB lower because the high-pass takes the body out of the test chord on purpose.

## The output: drive + VCA (new)
- **DRIVE:** soft saturation with a touch of 2nd harmonic (DC blocked). It is about unity gain for quiet signals and rounds off the peaks.
- **VCA compressor:** stereo-linked, threshold -12 dB, ratio 2:1, attack 8 ms, release 180 ms, +2 dB makeup. It glues the effect, dry and kick together. The kick pushes it a little, so the effect breathes with it.
- **Wet limiter:** before filter A's saturator, the wet signal is held under 0.9, so a loud engine (high trim, long feedback, a loud input) doesn't crush into it. With the input 12 dB too hot, every engine peaks between -1.8 and -3.3 dB.

## About the crushing at K0 70–90 % in FxEngines2
That range was STRINGS, BELLS and HALL. Their wet level was trimmed up by ×5, ×10 and ×2.4, then fed into a hard saturator, so a loud input crushed them. Here:
1. The resonator is gone.
2. The wet limiter above is in place.
3. The reverb now runs StarLab directly and recomputes its parameters every 32 samples instead of every 8. This was the heaviest part of the reverb engines. The size is fixed at unity, so it always runs one core tick per sample.
**If you still hear it, check whether LED 1 flashes red (CPU overload, also MIDI CC 29).** That tells us whether it is CPU or level.

## Controls (the same in every engine)
| Control | Does |
|---|---|
| **K0 ENGINE** (+ CV 1) | picks the engine (12 zones, with hysteresis; it switches after K0 has rested on a zone for 50 ms, and the old one rings out) |
| **K1 FX A** / **K2 FX B** (+ CV 2/3) | see the table |
| **K3 FILTER** (+ CV 4) | both filters, 120 Hz–20 kHz, B 2.5× above A |
| **K4 MOD DEPTH** (+ CV 5) | how far the clock moves the filters |
| **K5 KICK** | the kick's one knob. **CV 6 = kick trigger** |
| **K6 RESONANCE** (+ CV 7) | both filters |
| **SW0 MOD RATE** | 1 bar · 1 beat · 1/16 |
| **SW1 MOD SHAPE** | SWEEP · PUMP · STEPS |
| **Button** | HOLD on/off (LED 0 blinks white) |

Clock: the GATE jack, else USB MIDI clock, else the beat tracked from the input, else 120 BPM. USB MIDI is as before: any note plays the kick, the jacks go out on CC 20–26, the CPU on CC 29, and the scope on CC 30/31.

## Families and switching
Three families own the buffers. **DELAY** (engines 1–6) shares one 2 × 5.4 s line, so moving between them carries the echoes over. **CHORUS** is engines 7–8. **VERB** (9–12) covers StarLab, the reverse buffer and the post chorus. When you change family, the old one rings out for up to 0.5 s and is then cleared in the background, 16 kB per main-loop pass.

## Listening on a computer
```
cd tools
g++ -O2 -std=gnu++17 -I host -I ../../common -I ../../DaisySP/Source -I ../../DaisySP/Source/Utility fxspace_render.cpp ../../DaisySP/Source/Filters/svf.cpp -o fxspace_render.exe
fxspace_render.exe ../renders
```
Writes these to `renders/`:
- `fx_<n>_<engine>.wav`: every engine
- `mod_*.wav`: the 9 switch settings on DELAY
- `kick_knob_sweep.wav`
- `k0_sweep_all_engines.wav` and `k0_fast_flicks.wav`
- `jump_hall_to_delay.wav`, `jump_delay_to_chorus.wav`, `jump_delay_to_reverse.wav`
- `loud_delay.wav` and `loud_hall.wav`: the input 12 dB too hot

It also checks for NaNs and clipping with every knob at max.

## Build
```
make            # build/VersioBeatMidiFxSpace.bin
```
DSP: `common/FxSpaceEngine.h`, plus `StarLabCommon/StarLabEngine.h` and `BeatTracker.h`, unchanged. 128 kB in SRAM, 7.1 MB SDRAM (13 MB before).

## Status
Builds clean. The PC renders show no NaNs and no clipping in any engine, switch setting, stress run or loud-input run. Not yet tried on hardware: the CPU load of SHIMMER/HALL while another family rings out, and how the drive/VCA amount feels.
